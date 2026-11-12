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

# Makes the hybrid ML-DSA-87 key of an Android signing key set (see .ci/githubactions/android_sign_apks.sh):
# hybrid-mldsa.pk8, the private key, and hybrid-mldsa.x509.der, a self-signed certificate valid for 20,000 days, in
# the current folder. It never overwrites either file.
#
# Usage: make_mldsa_key.py
# Expects, in the environment:
#   WZ_KEY_PASS   the key set's password, which encrypts the key
#   WZ_KEY_CN     the certificate's common name
#
# Needs the cryptography package (tested with 51.0.1). keytool can make ML-DSA keys only from JDK 24, and cryptography
# can't put them in a PKCS#12 keystore, so the key is an encrypted PKCS#8 file, which apksigner reads directly. It's
# encrypted here rather than by cryptography, which uses only 2,048 rounds of PBKDF2 for PKCS#8. (apksigner can't read
# keys encrypted with scrypt.)

import datetime
import os

from cryptography import x509
from cryptography.hazmat.primitives import hashes, padding, serialization
from cryptography.hazmat.primitives.asymmetric import mldsa
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives.kdf.pbkdf2 import PBKDF2HMAC
from cryptography.x509.oid import NameOID

PBKDF2_ROUNDS = 1_000_000  # PBKDF2-HMAC-SHA512, then AES-256-CBC (PBES2)


def der(tag, body):
    n = len(body)
    if n < 0x80:
        return bytes([tag, n]) + body
    size = n.to_bytes((n.bit_length() + 7) // 8, "big")
    return bytes([tag, 0x80 | len(size)]) + size + body


def der_int(v):
    return der(0x02, v.to_bytes(v.bit_length() // 8 + 1, "big"))


def pkcs8(k):
    return k.private_bytes(serialization.Encoding.DER, serialization.PrivateFormat.PKCS8, serialization.NoEncryption())


def encrypt_pkcs8(plain, password):
    salt, iv = os.urandom(16), os.urandom(16)
    kek = PBKDF2HMAC(hashes.SHA512(), 32, salt, PBKDF2_ROUNDS).derive(password)
    padder = padding.PKCS7(128).padder()
    enc = Cipher(algorithms.AES(kek), modes.CBC(iv)).encryptor()
    data = enc.update(padder.update(plain) + padder.finalize()) + enc.finalize()
    oid_pbes2 = bytes.fromhex("06092a864886f70d01050d")
    oid_pbkdf2 = bytes.fromhex("06092a864886f70d01050c")
    oid_hmac_sha512 = bytes.fromhex("06082a864886f70d020b")
    oid_aes256_cbc = bytes.fromhex("060960864801650304012a")
    prf = der(0x30, oid_hmac_sha512 + b"\x05\x00")
    kdf = der(0x30, oid_pbkdf2 + der(0x30, der(0x04, salt) + der_int(PBKDF2_ROUNDS) + prf))
    scheme = der(0x30, oid_aes256_cbc + der(0x04, iv))
    alg = der(0x30, oid_pbes2 + der(0x30, kdf + scheme))
    return der(0x30, alg + der(0x04, data))


password = os.environ["WZ_KEY_PASS"].encode()
key = mldsa.MLDSA87PrivateKey.generate()
name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, os.environ["WZ_KEY_CN"])])
now = datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0)
cert = (
    x509.CertificateBuilder()
    .subject_name(name)
    .issuer_name(name)
    .public_key(key.public_key())
    .serial_number(x509.random_serial_number())
    .not_valid_before(now)
    .not_valid_after(now + datetime.timedelta(days=20000))
    .sign(key, None)
)


plain = pkcs8(key)
encrypted = encrypt_pkcs8(plain, password)
assert pkcs8(serialization.load_der_private_key(encrypted, password)) == plain
with open("hybrid-mldsa.pk8", "xb") as f:
    f.write(encrypted)
with open("hybrid-mldsa.x509.der", "xb") as f:
    f.write(cert.public_bytes(serialization.Encoding.DER))
print("Wrote hybrid-mldsa.pk8 and hybrid-mldsa.x509.der")
