// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Additional terms under Section 7 of the GNU General Public License
	version 3 apply to this file: version 1.0 of the Warzone 2100
	additional terms, or (at your option) any later version, as published
	by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
	the top-level directory of the source distribution. This notice must
	be kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/


package net.wz2100.warzone2100;

import android.os.Build;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyInfo;
import android.security.keystore.KeyProperties;
import android.util.Log;

import java.security.KeyFactory;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.Signature;
import java.security.cert.Certificate;
import java.security.spec.ECGenParameterSpec;

// The device key for device attestation to the lobby: an ECDSA P-384 key in Android Keystore, in secure hardware
// (the TEE: StrongBox only does P-256), created with key attestation. Each method may block for a while (up to seconds
// for generation), so the game calls them from a worker thread.
final class WZ2100DeviceKey {
	private static final String TAG = "WZ2100DeviceKey";
	private static final String KEYSTORE = "AndroidKeyStore";

	private WZ2100DeviceKey() {}

	private static KeyStore keyStore() throws Exception {
		KeyStore keyStore = KeyStore.getInstance(KEYSTORE);
		keyStore.load(null);
		return keyStore;
	}

	// Creates the key `alias` (replacing any key of that name), with `challenge` as its attestation challenge. Returns
	// the attestation certificate chain, leaf first, or null if the key couldn't be made in secure hardware.
	static byte[][] generate(String alias, byte[] challenge) {
		try {
			KeyStore keyStore = keyStore();
			if (keyStore.containsAlias(alias)) {
				keyStore.deleteEntry(alias);
			}
			KeyPairGenerator generator = KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_EC, KEYSTORE);
			generator.initialize(new KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_SIGN)
				.setAlgorithmParameterSpec(new ECGenParameterSpec("secp384r1"))
				.setDigests(KeyProperties.DIGEST_SHA384)
				.setAttestationChallenge(challenge)
				.build());
			KeyPair keyPair = generator.generateKeyPair();
			if (!inSecureHardware(keyPair.getPrivate())) {
				Log.w(TAG, "The device key isn't in secure hardware");
				delete(alias);
				return null;
			}
			Certificate[] chain = keyStore.getCertificateChain(alias);
			if (chain == null || chain.length < 2) {
				Log.w(TAG, "No attestation certificate chain");
				delete(alias);
				return null;
			}
			byte[][] encoded = new byte[chain.length][];
			for (int i = 0; i < chain.length; i++) {
				encoded[i] = chain[i].getEncoded();
			}
			return encoded;
		} catch (Exception e) {
			Log.w(TAG, "Couldn't create the device key: " + e);
			delete(alias);
			return null;
		}
	}

	private static boolean inSecureHardware(PrivateKey key) throws Exception {
		KeyInfo info = KeyFactory.getInstance(key.getAlgorithm(), KEYSTORE).getKeySpec(key, KeyInfo.class);
		if (Build.VERSION.SDK_INT >= 31) {
			int level = info.getSecurityLevel();
			return level == KeyProperties.SECURITY_LEVEL_TRUSTED_ENVIRONMENT
				|| level == KeyProperties.SECURITY_LEVEL_STRONGBOX;
		}
		return info.isInsideSecureHardware();
	}

	// ECDSA over the SHA-384 of `message`, ASN.1 DER encoded, or null
	static byte[] sign(String alias, byte[] message) {
		try {
			KeyStore.Entry entry = keyStore().getEntry(alias, null);
			if (!(entry instanceof KeyStore.PrivateKeyEntry)) {
				return null;
			}
			Signature signature = Signature.getInstance("SHA384withECDSA");
			signature.initSign(((KeyStore.PrivateKeyEntry) entry).getPrivateKey());
			signature.update(message);
			return signature.sign();
		} catch (Exception e) {
			Log.w(TAG, "Couldn't sign with the device key: " + e);
			return null;
		}
	}

	static boolean exists(String alias) {
		try {
			return keyStore().containsAlias(alias);
		} catch (Exception e) {
			return false;
		}
	}

	static void delete(String alias) {
		try {
			KeyStore keyStore = keyStore();
			if (keyStore.containsAlias(alias)) {
				keyStore.deleteEntry(alias);
			}
		} catch (Exception e) {
			Log.w(TAG, "Couldn't delete the device key: " + e);
		}
	}
}
