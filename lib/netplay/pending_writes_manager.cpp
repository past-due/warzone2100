// SPDX-License-Identifier: GPL-2.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2025  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/

#include "pending_writes_manager.h"

#include "lib/framework/frame.h" // for ASSERT
#include "lib/netplay/descriptor_set.h"
#include "lib/netplay/client_connection.h"
#include "lib/netplay/wz_connection_provider.h"

#include <algorithm>
#include <system_error>

// How long a closed connection is kept to deliver its remaining data (enough for about six TCP retransmissions)
static constexpr std::chrono::seconds CLOSE_TIMEOUT{ 20 };
// How long after closing a connection to keep sending if the other side has closed it too (it may still wait for a reply)
static constexpr std::chrono::seconds SEND_AFTER_CLOSED_BY_OTHER_SIDE_TIMEOUT{ 1 };
static constexpr size_t MAX_CLOSING_CONNECTIONS = 64;
static constexpr int32_t CLOSING_CHECK_INTERVAL_MS = 20;
// How long to wait at exit for the other side to notice that a connection was closed
static constexpr std::chrono::seconds EXIT_CLOSE_NOTICE_TIMEOUT{ 1 };
static constexpr int32_t NO_PROGRESS_RETRY_DELAY_MS = 5;

// Whether a failed send may succeed if repeated later
static bool isTransientSendError(const std::error_code& ec)
{
	return ec == std::errc::interrupted
		|| ec == std::errc::resource_unavailable_try_again
		|| ec == std::errc::operation_would_block
		|| ec == std::errc::no_buffer_space;
}

PendingWritesManager::PendingWritesManager()
	: mtx_(wzMutexCreate())
{ }

PendingWritesManager::~PendingWritesManager()
{
	deinitialize();
	wzMutexDestroy(mtx_);
	mtx_ = nullptr;
}

void PendingWritesManager::deinitialize(std::chrono::steady_clock::time_point drainDeadline)
{
	if (thread_ == nullptr)
	{
		// No-op in case of a repeated `deinitialize()` call
		return;
	}
	while (std::chrono::steady_clock::now() < drainDeadline && hasClosingConnections(GracefulCloseStatus::InProgress))
	{
		wzDelay(5);
	}
	const auto noticeDeadline = std::min(drainDeadline, std::chrono::steady_clock::now() + EXIT_CLOSE_NOTICE_TIMEOUT);
	while (std::chrono::steady_clock::now() < noticeDeadline && hasClosingConnections(GracefulCloseStatus::Delivered))
	{
		wzDelay(5);
	}
	// NOTE: The thread releases `mtx_` while polling `writableSet_`,
	// so it must be stopped before any of its state is touched.
	wzMutexLock(mtx_);
	stopRequested_ = true;
	wzMutexUnlock(mtx_);
	wzSemaphorePost(sema_);  // Wake up the thread, so it can quit.
	wzThreadJoin(thread_);
	thread_ = nullptr;

	// Connections handed over for deferred deletion by `safeDispose()` are owned by this manager.
	// Any data still pending is dropped.
	ConnectionThreadWriteMap abandonedWrites;
	std::vector<ClosingConnection> abandonedConnections;
	wzMutexLock(mtx_);
	abandonedWrites.swap(pendingWrites_);
	abandonedConnections.swap(closingConnections_);
	wzMutexUnlock(mtx_);
	for (const auto& closing : abandonedConnections)
	{
		delete closing.conn;
	}
	for (auto& pendingConnWrite : abandonedWrites)
	{
		if (pendingConnWrite.first->deleteLaterRequested())
		{
			delete pendingConnWrite.first;
		}
	}
	writableSet_.reset();

	wzMutexLock(mtx_);
	wzSemaphoreDestroy(sema_);
	sema_ = nullptr;
	wzMutexUnlock(mtx_);
}

void PendingWritesManager::initialize(WzConnectionProvider& connProvider)
{
	if (thread_ != nullptr)
	{
		// No-op in case of a repeated `initialize()` call
		return;
	}
	writableSet_ = connProvider.newDescriptorSet(PollEventType::WRITABLE);
	stopRequested_ = false;
	sema_ = wzSemaphoreCreate(0);
	thread_ = wzThreadCreate(pendingWritesThreadFunction, reinterpret_cast<void*>(this), "WzPendingWrites");
	wzThreadStart(thread_);
}

net::result<int> PendingWritesManager::checkConnectionsWritable(IDescriptorSet& writableSet, std::chrono::milliseconds timeout)
{
	if (writableSet.empty())
	{
		return 0;
	}

	wzMutexUnlock(mtx_);
	const auto pollRes = writableSet.poll(timeout);
	wzMutexLock(mtx_);

	if (!pollRes.has_value())
	{
		const auto msg = pollRes.error().message();
		debug(LOG_ERROR, "poll failed: %s", msg.c_str());
		return pollRes;
	}

	if (pollRes.value() == 0)
	{
		debug(LOG_WARNING, "poll timed out after waiting for %u milliseconds", static_cast<unsigned int>(timeout.count()));
		return 0;
	}

	return pollRes.value();
}

bool PendingWritesManager::hasClosingConnections(GracefulCloseStatus status) const
{
	bool result = false;
	executeUnderLock([this, status, &result]
	{
		result = std::any_of(closingConnections_.begin(), closingConnections_.end(),
			[status](const ClosingConnection& closing) { return closing.status == status; });
		if (!result && status == GracefulCloseStatus::InProgress)
		{
			result = std::any_of(pendingWrites_.begin(), pendingWrites_.end(),
				[](const ConnectionThreadWriteMap::value_type& pendingConnWrite) { return pendingConnWrite.first->deleteLaterRequested(); });
		}
	});
	return result;
}

void PendingWritesManager::finishClose(IClientConnection* conn)
{
	conn->beginGracefulClose();
	const auto status = conn->updateGracefulClose();
	if (status == GracefulCloseStatus::Finished)
	{
		delete conn;
		return;
	}
	if (closingConnections_.size() >= MAX_CLOSING_CONNECTIONS)
	{
		// Make room, preferably without losing any data
		auto it = std::find_if(closingConnections_.begin(), closingConnections_.end(),
			[](const ClosingConnection& closing) { return closing.status == GracefulCloseStatus::Delivered; });
		if (it == closingConnections_.end())
		{
			it = closingConnections_.begin();
		}
		delete it->conn;
		closingConnections_.erase(it);
	}
	closingConnections_.push_back({conn, status});
}

void PendingWritesManager::updateClosingConnections()
{
	const auto now = std::chrono::steady_clock::now();
	for (auto it = closingConnections_.begin(); it != closingConnections_.end();)
	{
		IClientConnection* conn = it->conn;
		it->status = conn->updateGracefulClose();
		if (it->status != GracefulCloseStatus::Finished && now < conn->deleteDeadline())
		{
			++it;
			continue;
		}
		if (it->status == GracefulCloseStatus::InProgress)
		{
			debug(LOG_NET, "Connection %p was not closed by the other side in time", static_cast<void*>(conn));
		}
		it = closingConnections_.erase(it);
		delete conn;
	}
}

PendingWritesManager::ConnectionThreadWriteMap::iterator PendingWritesManager::finishWrites(ConnectionThreadWriteMap::iterator it)
{
	IClientConnection* conn = it->first;
	const auto next = pendingWrites_.erase(it);
	if (conn->deleteLaterRequested())
	{
		finishClose(conn);
	}
	return next;
}

PendingWritesManager::ConnectionThreadWriteMap::iterator PendingWritesManager::failWrites(ConnectionThreadWriteMap::iterator it, const std::error_code& ec)
{
	IClientConnection* conn = it->first;
	const auto errMsg = ec.message();
	debug(LOG_NET, "Connection %p is broken, dropping %zu unsent bytes: %s", static_cast<void*>(conn), it->second.size(), errMsg.c_str());
	const auto next = pendingWrites_.erase(it);
	if (conn->deleteLaterRequested())
	{
		delete conn;
	}
	else
	{
		conn->setWriteErrorCode(ec);
	}
	return next;
}

void PendingWritesManager::populateWritableSet(IDescriptorSet& writableSet)
{
	const auto now = std::chrono::steady_clock::now();
	constexpr auto REMAINING_TIME_TO_CHECK = CLOSE_TIMEOUT - SEND_AFTER_CLOSED_BY_OTHER_SIDE_TIMEOUT;
	for (auto it = pendingWrites_.begin(); it != pendingWrites_.end();)
	{
		if (it->second.empty())
		{
			ASSERT(false, "Empty buffer for pending socket writes"); // This shouldn't happen!
			it = finishWrites(it);
		}
		else if (it->first->deleteLaterRequested() && now >= it->first->deleteDeadline())
		{
			it = failWrites(it, std::make_error_code(std::errc::timed_out));
		}
		else if (it->first->deleteLaterRequested() && it->first->deleteDeadline() - now < REMAINING_TIME_TO_CHECK && it->first->isClosedByOtherSide())
		{
			it = failWrites(it, std::make_error_code(std::errc::connection_reset));
		}
		else if (!writableSet.add(it->first))
		{
			// Can't be polled, so it would never be written to
			it = failWrites(it, std::make_error_code(std::errc::bad_file_descriptor));
		}
		else
		{
			++it;
		}
	}
}

void PendingWritesManager::threadImplFunction()
{
	wzMutexLock(mtx_);
	while (!stopRequested_)
	{
		static constexpr std::chrono::milliseconds WRITABLE_CHECK_TIMEOUT{ 50 };
		updateClosingConnections();
		// Check if we can write to some connections.
		writableSet_->clear();
		populateWritableSet(*writableSet_);
		ASSERT(!writableSet_->empty() || pendingWrites_.empty(), "writableSet must not be empty if there are pending writes.");

		const auto checkWritableRes = checkConnectionsWritable(*writableSet_, WRITABLE_CHECK_TIMEOUT);
		// Retry right away if polling has timed out, or if any progress is made below
		bool shouldRetryNow = checkWritableRes.has_value() && checkWritableRes.value() == 0;

		if (checkWritableRes.has_value() && checkWritableRes.value() != 0)
		{
			for (auto connIt = pendingWrites_.begin(); connIt != pendingWrites_.end();)
			{
				auto currentIt = connIt;
				++connIt;

				IClientConnection* conn = currentIt->first;
				ConnectionWriteQueue& writeQueue = currentIt->second;
				ASSERT(!writeQueue.empty(), "writeQueue[sock] must not be empty.");

				const auto isSetResult = writableSet_->isSet(conn);
				if (!isSetResult.has_value())
				{
					// Poll returned some fatal error state for the connection
					const bool isInvalid = isSetResult.error() == IDescriptorSet::ErroredState::InvalidConn;
					debug(isInvalid ? LOG_ERROR : LOG_NET, "Polling connection %p failed: state %d", static_cast<void*>(conn), static_cast<int>(isSetResult.error()));
					failWrites(currentIt, std::make_error_code(isInvalid ? std::errc::bad_file_descriptor : std::errc::connection_reset));
					shouldRetryNow = true;
					continue;
				}

				if (!isSetResult.value() || writeQueue.empty())
				{
					continue;  // This connection is not ready for writing, or we don't have anything to write.
				}

				// Write data.
				const auto retSent = conn->sendImpl(writeQueue);
				if (!retSent.has_value())
				{
					// NOTE: Don't check `connectionStatus()` here. A broken connection with unread data still looks open.
					if (!conn->isValid() || !isTransientSendError(retSent.error()))
					{
						failWrites(currentIt, retSent.error());  // Connection broken, don't try writing to it again.
						shouldRetryNow = true;
					}
					continue;
				}

				// Erase as much data as written.
				ASSERT(retSent.value() >= 0 && static_cast<size_t>(retSent.value()) <= writeQueue.size(),
					"sendImpl reported %zd bytes sent, but the write queue only holds %zu", static_cast<ssize_t>(retSent.value()), writeQueue.size());
				size_t sentCount = (retSent.value() >= 0) ? static_cast<size_t>(retSent.value()) : 0;
				if (sentCount > writeQueue.size())
				{
					sentCount = writeQueue.size();
				}
				shouldRetryNow |= sentCount > 0;
				writeQueue.erase(writeQueue.begin(), writeQueue.begin() + sentCount);
				if (writeQueue.empty())
				{
					finishWrites(currentIt);  // Nothing left to write, delete from pending list.
				}
			}
		}
		if (pendingWrites_.empty())
		{
			// Nothing to do, expect to wait.
			const bool isClosing = !closingConnections_.empty();
			wzMutexUnlock(mtx_);
			if (isClosing)
			{
				wzSemaphoreWaitTimeout(sema_, CLOSING_CHECK_INTERVAL_MS);
			}
			else
			{
				wzSemaphoreWait(sema_);
			}
			wzMutexLock(mtx_);
		}
		else if (!shouldRetryNow)
		{
			// Don't spin (GNS connections are always writable, even if their send buffer is full)
			wzMutexUnlock(mtx_);
			wzSemaphoreWaitTimeout(sema_, NO_PROGRESS_RETRY_DELAY_MS);
			wzMutexLock(mtx_);
		}
	}
	wzMutexUnlock(mtx_);
}

void PendingWritesManager::clearPendingWrites(IClientConnection* conn)
{
	executeUnderLock([this, conn]
	{
		const auto it = pendingWrites_.find(conn);
		if (it == pendingWrites_.end())
		{
			return;
		}
		ASSERT(!conn->deleteLaterRequested(), "clearPendingWrites() called for a connection pending deferred deletion");
		pendingWrites_.erase(it);
	});
}

void PendingWritesManager::safeDispose(IClientConnection* conn)
{
	executeUnderLock([this, conn]
	{
		auto connProvider = conn->connProvider_.lock();
		ASSERT(connProvider != nullptr, "IClientConnection::connProvider_ has gone away before safeDispose!");

		if (stopRequested_ || sema_ == nullptr)
		{
			// There's no thread to finish closing the connection
			pendingWrites_.erase(conn);
			if (connProvider)
			{
				connProvider->disposeConnection(conn);
			}
			delete conn;
			return;
		}

		// The writer thread may delete the connection, so the connection provider must drop its references to it first
		if (connProvider)
		{
			connProvider->detachConnection(conn);
		}
		if (!conn->wasWrittenTo())
		{
			delete conn; // There's nothing to deliver
			return;
		}
		conn->requestDeleteLater(std::chrono::steady_clock::now() + CLOSE_TIMEOUT);
		if (pendingWrites_.count(conn) == 0)
		{
			finishClose(conn);
			wzSemaphorePost(sema_); // The thread may be waiting without a timeout
		}
	});
}

int pendingWritesThreadFunction(void* data)
{
	PendingWritesManager* inst = reinterpret_cast<PendingWritesManager*>(data);
	inst->threadImplFunction();
	// Return value ignored
	return 0;
}
