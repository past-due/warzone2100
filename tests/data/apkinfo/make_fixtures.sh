#!/bin/sh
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

# Generates the APK fixtures for tests/apkinfo_test.cpp: tiny APKs signed by apksigner with
# throwaway test keys, plus the expected results, taken from apksigner's own verifier (not from the
# code under test):
#   signers.tsv          for each fixture and Android API level, the signature scheme the platform
#                        uses and its signers' certificate SHA-256s ("apksigner verify --print-certs")
#   keyedhash.tsv        keyed-hash ("apk" hash request) answers over the fixtures, computed by an
#                        independent implementation of the format in src/buildprovenance/wzkeyedhash.h
#                        (Python's hashlib), as a server would compute them from the official APK
#
# The keys are generated fresh and thrown away, so every run gives different fixtures.
# NOTE: The fixtures aren't committed (F-Droid's scanner deletes every .apk file in the source tree).
# CI generates them and runs the test, and apkinfo_test reads them from WZ_APKINFO_FIXTURES_DIR.
#
# Usage: ANDROID_HOME=/path/to/sdk tests/data/apkinfo/make_fixtures.sh <output directory>
# Needs: build-tools 37.0.0 or later (apksigner with v3.2 signing, zipalign), a JDK (keytool), python3, and a
# Python with the cryptography package's ML-DSA support (tested with 51.0) as $PYTHON (default: python3).

set -eu

mkdir -p "${1:?usage: make_fixtures.sh <output directory>}"
OUT="$(cd "$1" && pwd)"
BT="${BUILD_TOOLS:-$(ls -d "${ANDROID_HOME:?set ANDROID_HOME}"/build-tools/* | sort -V | tail -n 1)}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
cd "$WORK"
unset JAVA_TOOL_OPTIONS || true

SDKS="29 30 32 33 35 36 37"
PASS=testpass

key() { # name, keyalg args..., dname
	name="$1"; dname="$2"; shift 2
	keytool -genkeypair -keystore "$name.p12" -storetype PKCS12 -storepass "$PASS" -alias "$name" \
		-validity 36500 -dname "$dname" "$@" >/dev/null 2>&1
}
key a "CN=WZ apkinfo test a" -keyalg EC -groupname secp256r1 -sigalg SHA256withECDSA
key b "CN=WZ apkinfo test b" -keyalg EC -groupname secp256r1 -sigalg SHA256withECDSA
# Like the SDK's debug.keystore
key debug "C=US, O=Android, CN=Android Debug" -keyalg RSA -keysize 2048 -sigalg SHA256withRSA
# The v3.2 hybrid pair: a new classical key (RSA 4096), and an ML-DSA-87 key with a self-signed certificate (as
# files: keytool has ML-DSA only from JDK 24)
key hybrid "CN=WZ apkinfo test hybrid" -keyalg RSA -keysize 4096 -sigalg SHA256withRSA
"${PYTHON:-python3}" -I - <<'EOF'
import datetime
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import mldsa
key = mldsa.MLDSA87PrivateKey.generate()
name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, 'WZ apkinfo test pqc')])
start = datetime.datetime(2026, 1, 1)
cert = x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(key.public_key()).serial_number(1) \
    .not_valid_before(start).not_valid_after(start + datetime.timedelta(days=36500)).sign(key, None)
open('pqc.pk8', 'wb').write(key.private_bytes(serialization.Encoding.DER, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
open('pqc.x509.der', 'wb').write(cert.public_bytes(serialization.Encoding.DER))
EOF

# The unsigned APK: a manifest, a dex, a stored entry, zipaligned like a real release APK
python3 -I - <<'EOF'
import zipfile
with zipfile.ZipFile('base.zip', 'w') as z:
    for name, method, data in [('AndroidManifest.xml', zipfile.ZIP_DEFLATED, b'manifest ' * 20),
                               ('classes.dex', zipfile.ZIP_DEFLATED, b'dex ' * 50),
                               ('assets/stored.bin', zipfile.ZIP_STORED, bytes(range(256)) * 16)]:
        info = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
        info.compress_type = method
        z.writestr(info, data)
EOF
"$BT/zipalign" -f -P 16 4 base.zip unsigned.apk

sign() { # out, args...
	out="$1"; shift
	"$BT/apksigner" sign --min-sdk-version 29 "$@" --out "$out" unsigned.apk
}
ks() { echo "--ks $1.p12 --ks-key-alias $1 --ks-pass pass:$PASS"; }
pqc() { echo "--key pqc.pk8 --cert pqc.x509.der"; }
# shellcheck disable=SC2046
{
	"$BT/apksigner" rotate --out lineage --old-signer $(ks a) --new-signer $(ks b)
	# Both hybrid signers descend from the original key, which may roll back to begin with
	"$BT/apksigner" rotate --out lineage-hybrid --old-signer $(ks a) --set-rollback true --new-signer $(ks hybrid)
	"$BT/apksigner" rotate --out lineage-pqc --old-signer $(ks a) --set-rollback true --new-signer $(pqc)
}

# shellcheck disable=SC2046
{
	sign v1.apk $(ks a) --v1-signing-enabled true --v2-signing-enabled false --v3-signing-enabled false
	sign v2.apk $(ks a) --v1-signing-enabled false --v2-signing-enabled true --v3-signing-enabled false
	sign v2-two-signers.apk $(ks a) --next-signer $(ks b) --v1-signing-enabled false --v2-signing-enabled true --v3-signing-enabled false
	sign v3.apk $(ks a) --v1-signing-enabled false
	sign v3-debug.apk $(ks debug) --v1-signing-enabled false
	# Key rotation a -> b, as apksigner does it by default: v3 keeps a, v3.1 adds b for API 33+
	sign v31-rotated.apk $(ks a) --next-signer $(ks b) --lineage lineage --v1-signing-enabled false
	# Key rotation a -> b in v3 itself (for all supported versions)
	sign v3-rotated.apk $(ks a) --next-signer $(ks b) --lineage lineage --rotation-min-sdk-version 28 --v1-signing-enabled false
	# The original key in v3, and the hybrid pair in v3.2 (API 37+)
	sign v32-hybrid.apk $(ks a) --next-signer $(ks hybrid) --hybrid-signer-role classical --signer-lineage lineage-hybrid \
		--next-signer $(pqc) --hybrid-signer-role pqc --signer-lineage lineage-pqc --v1-signing-enabled false
}

FIXTURES="unsigned.apk v1.apk v2.apk v2-two-signers.apk v3.apk v3-debug.apk v31-rotated.apk v3-rotated.apk v32-hybrid.apk"

{
	printf '# Generated by make_fixtures.sh from "apksigner verify --print-certs" (%s)\n' "$("$BT/apksigner" version)"
	printf '# fixture\tapi level\tscheme\tsigner certificate SHA-256s (comma-separated; - for none)\n'
	for f in $FIXTURES; do
		for sdk in $SDKS; do
			if "$BT/apksigner" verify -v --print-certs --min-sdk-version "$sdk" --max-sdk-version "$sdk" "$f" > verify.txt 2>&1; then
				scheme=none
				for s in v2 v3 v3.1 v3.2; do
					if grep -q "^Verified using $s scheme (APK Signature Scheme $s): true" verify.txt; then scheme=$s; fi
				done
				# (A JAR-only signature counts as "none": the parser reads the APK Signing Block only.)
				# apksigner lists every scheme's signers, so only those of the scheme used count. For v3.2 that's
				# the post-quantum signer: the platform treats it as the current identity.
				case "$scheme" in
					v2) prefix="V2 Signer" ;;
					v3) prefix="V3.0 Signer" ;;
					v3.1) prefix="V3.1 Signer" ;;
					*) prefix="V3.2 Hybrid PQC Signer" ;;
				esac
				# Signers listed with a version range ("(minSdkVersion=33, maxSdkVersion=...)") count only if the
				# range contains this API level. One marked "(dev release=true)" targets a platform version still
				# in development, which a released platform of its minSdk skips.
				certs="$(awk -v sdk="$sdk" -v prefix="$prefix" '
					index($0, prefix) == 1 && / certificate SHA-256 digest: / {
						if (match($0, /minSdkVersion=[0-9]+( \(dev release=true\))?, maxSdkVersion=[0-9]+/)) {
							range = substr($0, RSTART, RLENGTH)
							dev = index(range, "dev release=true") > 0
							sub(/ \(dev release=true\)/, "", range)
							split(range, r, /[=,]/)
							if (sdk + 0 < r[2] + 0 || sdk + 0 > r[4] + 0) next
							if (dev && sdk + 0 == r[2] + 0) next
						}
						print $NF
					}' verify.txt | paste -s -d, -)"
				[ "$scheme" = none ] && certs=
			else
				scheme=none; certs=
			fi
			[ -n "$certs" ] || certs=-
			printf '%s\t%s\t%s\t%s\n' "$f" "$sdk" "$scheme" "$certs"
		done
	done
} > "$OUT/signers.tsv"

python3 -I - "$OUT" <<'EOF'
import hashlib, struct, sys
out = sys.argv[1]

def signing_block(data):
    # (offset, length) of the APK Signing Block, found from the EOCD's central directory offset
    eocd = data.rindex(b'PK\x05\x06')
    cd_offset = struct.unpack_from('<I', data, eocd + 16)[0]
    assert data[cd_offset - 16:cd_offset] == b'APK Sig Block 42'
    size = struct.unpack_from('<Q', data, cd_offset - 24)[0]
    return cd_offset - size - 8, size + 8

def answer(nonce, req_id, index, kind, ranges, data):
    descriptor = kind + ''.join(' %d+%d' % r for r in ranges)
    h = hashlib.blake2b(key=nonce, digest_size=32)
    for part in ('wz-hash-request-v1', req_id, str(index), descriptor):
        h.update(part.encode() + b'\0')
    for offset, length in ranges:
        h.update(data[offset:offset + length])  # only the bytes that exist
    return h.hexdigest()

rows = []
for fixture in ('v31-rotated.apk', 'v3-debug.apk'):
    data = open(fixture, 'rb').read()
    block = signing_block(data)
    cases = [
        ('whole file', [(0, len(data))]),
        ('signing block', [block]),
        ('head, signing block, past the end', [(0, 64), block, (len(data) - 10, 100)]),
    ]
    for i, (label, ranges) in enumerate(cases):
        nonce = bytes((i * 7 + n) & 0xFF for n in range(32))
        req_id = 'req-%d' % i
        rows.append((fixture, nonce.hex(), req_id, str(i), 'apk', ' '.join('%d+%d' % r for r in ranges),
                     answer(nonce, req_id, i, 'apk', ranges, data), label))

with open(out + '/keyedhash.tsv', 'w') as f:
    f.write('# Generated by make_fixtures.sh (an independent implementation of the wzkeyedhash format)\n')
    f.write('# fixture\tnonce\trequest id\ttarget index\tkind\tranges\tanswer\tdescription\n')
    for row in rows:
        f.write('\t'.join(row) + '\n')
EOF

for f in $FIXTURES; do cp "$f" "$OUT/$f"; done
echo "Wrote $(echo $FIXTURES | wc -w) fixtures, signers.tsv and keyedhash.tsv to $OUT"
