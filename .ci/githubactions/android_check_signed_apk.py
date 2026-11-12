#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later
#
# This file is part of Warzone 2100.
# Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)
#
# Warzone 2100 is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Additional terms under Section 7 of the GNU General Public License
# version 3 apply to this file: version 1.0 of the Warzone 2100
# additional terms, or (at your option) any later version, as published
# by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
# the top-level directory of the source distribution. This notice must
# be kept intact.
#
# Warzone 2100 is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.

# Checks that signing an APK added only the APK Signing Block: the signed APK, with that block taken out (and the
# central directory offset in the end of central directory record set back), must be the unsigned APK byte for byte.
#
# So a build of the same source differs from the signed APK only by its signature. (apksigner re-aligns the entries
# unless it's told to keep the existing alignment.)
#
# Usage: android_check_signed_apk.py SIGNED.apk UNSIGNED.apk
# Standard library only (it runs in the signing job).

import mmap
import struct
import sys

EOCD_SIGNATURE = b'PK\x05\x06'
EOCD_SIZE = 22
SIGNING_BLOCK_MAGIC = b'APK Sig Block 42'


def fail(message):
    print(f'::error ::{message}')
    sys.exit(1)


def find_eocd(data, name):
    # The end of central directory record is followed only by its comment (at most 65535 bytes)
    start = max(0, len(data) - EOCD_SIZE - 0xFFFF)
    pos = data.rfind(EOCD_SIGNATURE, start)
    while pos >= 0:
        comment_length = struct.unpack_from('<H', data, pos + 20)[0]
        if pos + EOCD_SIZE + comment_length == len(data):
            return pos
        pos = data.rfind(EOCD_SIGNATURE, start, pos)
    fail(f'{name}: no end of central directory record')


def central_directory_offset(data, eocd, name):
    offset = struct.unpack_from('<I', data, eocd + 16)[0]
    if offset == 0xFFFFFFFF:
        fail(f'{name}: ZIP64 archives are not supported')
    return offset


def same(a, a_start, b, b_start, length):
    chunk = 64 * 1024 * 1024
    for i in range(0, length, chunk):
        n = min(chunk, length - i)
        if a[a_start + i:a_start + i + n] != b[b_start + i:b_start + i + n]:
            return False
    return True


def main():
    if len(sys.argv) != 3:
        print(f'Usage: {sys.argv[0]} SIGNED.apk UNSIGNED.apk', file=sys.stderr)
        sys.exit(2)
    signed_path, unsigned_path = sys.argv[1], sys.argv[2]
    with open(signed_path, 'rb') as sf, open(unsigned_path, 'rb') as uf:
        signed = mmap.mmap(sf.fileno(), 0, access=mmap.ACCESS_READ)
        unsigned = mmap.mmap(uf.fileno(), 0, access=mmap.ACCESS_READ)

        s_eocd = find_eocd(signed, signed_path)
        s_cd = central_directory_offset(signed, s_eocd, signed_path)
        if s_cd < 32 or signed[s_cd - 16:s_cd] != SIGNING_BLOCK_MAGIC:
            fail(f'{signed_path}: no APK Signing Block')
        # The block: its size (excluding this first size field), the ID-value pairs, the size again, the magic
        block_size = struct.unpack_from('<Q', signed, s_cd - 24)[0]
        block_start = s_cd - block_size - 8
        if block_start < 0 or struct.unpack_from('<Q', signed, block_start)[0] != block_size:
            fail(f'{signed_path}: malformed APK Signing Block')

        u_eocd = find_eocd(unsigned, unsigned_path)
        u_cd = central_directory_offset(unsigned, u_eocd, unsigned_path)
        if u_cd >= 16 and unsigned[u_cd - 16:u_cd] == SIGNING_BLOCK_MAGIC:
            fail(f'{unsigned_path}: already has an APK Signing Block')

        problems = []
        # 1. The entries (everything before the central directory). apksigner may pad them with zeros, so the block
        #    starts on a 4096-byte boundary.
        padding = block_start - u_cd
        if padding < 0 or not same(signed, 0, unsigned, 0, u_cd):
            problems.append('the ZIP entries differ (re-aligned or re-compressed?)')
        elif padding > 0 and (padding >= 4096 or block_start % 4096 != 0 or signed[u_cd:block_start].count(0) != padding):
            problems.append(f'unexpected data ({padding} bytes) between the ZIP entries and the APK Signing Block')
        # 2. The central directory and the end of central directory record, apart from the central directory offset
        s_tail_length = len(signed) - s_cd
        u_tail_length = len(unsigned) - u_cd
        if s_tail_length != u_tail_length:
            problems.append('the central directory differs in size (entries added or removed?)')
        else:
            eocd_offset_field = (s_eocd - s_cd) + 16
            if not (same(signed, s_cd, unsigned, u_cd, eocd_offset_field)
                    and same(signed, s_cd + eocd_offset_field + 4, unsigned, u_cd + eocd_offset_field + 4,
                             s_tail_length - eocd_offset_field - 4)):
                problems.append('the central directory differs (entries added, removed or changed?)')
        if problems:
            fail(f'{signed_path}: signing changed more than the APK Signing Block: {"; ".join(problems)}')
        print(f'{signed_path}: OK, only the APK Signing Block ({block_size + 8} bytes, after {padding} bytes of padding) was added')


if __name__ == '__main__':
    main()
