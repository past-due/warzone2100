#!/bin/bash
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

# Signs the APKs in a folder, for the sign-android job of .github/workflows/CI_android.yml.
#
# Usage: android_sign_apks.sh UNSIGNED_DIR SIGNED_DIR
#
# Signs every UNSIGNED_DIR/*.apk into SIGNED_DIR, under the same name, with three keys:
#   - K0, the app's signing key, in the v2 and v3 signatures (Android 10 to 16)
#   - a hybrid pair, an RSA key and an ML-DSA key, each rotated from K0, in the v3.2 signature (APK Signature
#     Scheme v3.2, Android 17 and later)
# Then checks each signed APK:
#   - apksigner verifies it, with v2, v3 and v3.2 signatures
#   - the v3 signer's certificate SHA-256 is WZ_ANDROID_SIGNER_SHA256, and the v3.2 ML-DSA signer's is
#     WZ_ANDROID_SIGNER_PQC_SHA256
#   - signing added only the APK Signing Block, so a build of the same source differs from it only by
#     the signature (android_check_signed_apk.py)
#   - the alignment the build checked is unchanged
#
# Expects, in the environment:
#   BUILD_TOOLS                    the Android SDK build-tools folder (apksigner, zipalign), 37.0.0 or later
#   WZ_ANDROID_SIGNING_KEYS        the key set: a tar.gz of the files below, base64-encoded (a secret)
#   WZ_ANDROID_SIGNING_PASS        the key set's password, for every key in it (a secret)
#   WZ_ANDROID_SIGNER_SHA256       K0's certificate SHA-256 (hex, where colons and case don't matter)
#   WZ_ANDROID_SIGNER_PQC_SHA256   the ML-DSA key's certificate SHA-256 (likewise)
#
# The key set holds:
#   k0.p12                  K0 (PKCS#12, alias k0)
#   hybrid-rsa.p12          the hybrid RSA key (PKCS#12, alias hybrid-rsa)
#   hybrid-mldsa.pk8        the hybrid ML-DSA key (encrypted PKCS#8)
#   hybrid-mldsa.x509.der   its certificate
#   lineage-hybrid-rsa      the lineage from K0 to the hybrid RSA key (apksigner rotate)
#   lineage-hybrid-mldsa    the lineage from K0 to the hybrid ML-DSA key
#
# It runs only the SDK's own tools and scripts from the repository, never anything the build produced.

set -euo pipefail

if [ "$#" -ne 2 ]; then
  echo "Usage: $0 UNSIGNED_DIR SIGNED_DIR" >&2
  exit 2
fi
UNSIGNED_DIR="$1"
SIGNED_DIR="$2"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

for var in BUILD_TOOLS WZ_ANDROID_SIGNING_KEYS WZ_ANDROID_SIGNING_PASS WZ_ANDROID_SIGNER_SHA256 \
    WZ_ANDROID_SIGNER_PQC_SHA256; do
  if [ -z "${!var:-}" ]; then
    echo "::error ::${var} is not set"
    exit 1
  fi
done
# normalize_sha256 VAR RESULT_VAR
normalize_sha256() {
  local digest
  digest="$(echo "${!1}" | tr -d ': ' | tr '[:upper:]' '[:lower:]')"
  if ! echo "${digest}" | grep -qE '^[0-9a-f]{64}$'; then
    echo "::error ::$1 is not a SHA-256 digest"
    exit 1
  fi
  printf -v "$2" '%s' "${digest}"
}
normalize_sha256 WZ_ANDROID_SIGNER_SHA256 EXPECTED_SHA256
normalize_sha256 WZ_ANDROID_SIGNER_PQC_SHA256 EXPECTED_PQC_SHA256

shopt -s nullglob
APKS=("${UNSIGNED_DIR}"/*.apk)
if [ "${#APKS[@]}" -eq 0 ]; then
  echo "::error ::No APKs in ${UNSIGNED_DIR}"
  exit 1
fi
mkdir -p "${SIGNED_DIR}"

# The keys exist on disk only while signing
KEY_FILES=(k0.p12 hybrid-rsa.p12 hybrid-mldsa.pk8 hybrid-mldsa.x509.der lineage-hybrid-rsa lineage-hybrid-mldsa)
KEY_DIR="$(mktemp -d "${RUNNER_TEMP:-/tmp}/wz-android-keys.XXXXXX")"
remove_keys() {
  local file
  for file in "${KEY_FILES[@]}"; do
    if [ -f "${KEY_DIR}/${file}" ]; then
      shred -u "${KEY_DIR}/${file}" 2>/dev/null || rm -f "${KEY_DIR}/${file}"
    fi
  done
  rmdir "${KEY_DIR}" 2>/dev/null || true
}
# If signing fails, apksigner may leave a partly written APK
cleanup_after_failure() {
  remove_keys
  rm -f "${SIGNED_DIR}"/*.apk
}
trap cleanup_after_failure EXIT
# Only the key set's own files are extracted, and tar fails if one is missing
if ! (umask 077 && printf '%s' "${WZ_ANDROID_SIGNING_KEYS}" | base64 -d \
    | tar -xzf - -C "${KEY_DIR}" --no-same-owner --no-same-permissions -- "${KEY_FILES[@]}"); then
  echo "::error ::WZ_ANDROID_SIGNING_KEYS is not a key set (a base64-encoded tar.gz of ${KEY_FILES[*]})"
  exit 1
fi
if [ "$(sha256sum "${KEY_DIR}/hybrid-mldsa.x509.der" | cut -d ' ' -f 1)" != "${EXPECTED_PQC_SHA256}" ]; then
  echo "::error ::The key set's ML-DSA certificate doesn't match WZ_ANDROID_SIGNER_PQC_SHA256"
  exit 1
fi

SIGNER_K0=(--ks "${KEY_DIR}/k0.p12" --ks-type PKCS12 --ks-key-alias k0 --ks-pass env:WZ_ANDROID_SIGNING_PASS)
SIGNER_HYBRID_RSA=(--ks "${KEY_DIR}/hybrid-rsa.p12" --ks-type PKCS12 --ks-key-alias hybrid-rsa
  --ks-pass env:WZ_ANDROID_SIGNING_PASS
  --signer-lineage "${KEY_DIR}/lineage-hybrid-rsa" --hybrid-signer-role classical)
SIGNER_HYBRID_MLDSA=(--key "${KEY_DIR}/hybrid-mldsa.pk8" --cert "${KEY_DIR}/hybrid-mldsa.x509.der"
  --key-pass env:WZ_ANDROID_SIGNING_PASS
  --signer-lineage "${KEY_DIR}/lineage-hybrid-mldsa" --hybrid-signer-role pqc)

for apk in "${APKS[@]}"; do
  name="$(basename "${apk}")"
  echo "Signing ${name}"
  # v2, v3 and v3.2 only: no v1 (JAR) signature, which would add META-INF entries, and no v4 (.idsig) file.
  # --alignment-preserved: otherwise apksigner re-aligns the entries, and a build of the same source would differ
  # by more than the signature.
  "${BUILD_TOOLS}/apksigner" sign \
    --v1-signing-enabled false --v2-signing-enabled true --v3-signing-enabled true --v4-signing-enabled false \
    --alignment-preserved true \
    "${SIGNER_K0[@]}" --next-signer "${SIGNER_HYBRID_RSA[@]}" --next-signer "${SIGNER_HYBRID_MLDSA[@]}" \
    --out "${SIGNED_DIR}/${name}" "${apk}"
done
trap - EXIT
remove_keys

status=0
for apk in "${APKS[@]}"; do
  name="$(basename "${apk}")"
  signed="${SIGNED_DIR}/${name}"
  echo "::group::Check ${name}"
  # (--min-sdk-version 24: from the APK's own minSdkVersion, 29, apksigner would only check the v3 signatures)
  if ! verify_output="$("${BUILD_TOOLS}/apksigner" verify --verbose --print-certs --min-sdk-version 24 "${signed}" 2>&1)"; then
    echo "${verify_output}"
    echo "::error ::${name}: apksigner verify failed"
    status=1
    echo "::endgroup::"
    continue
  fi
  echo "${verify_output}" | grep -E '^(Verified using|Number of signers|V3\.[02] .*(certificate (DN|SHA-256)|key algorithm))'
  for scheme in v2 v3 v3.2; do
    if ! echo "${verify_output}" | grep -qxF "Verified using ${scheme} scheme (APK Signature Scheme ${scheme}): true"; then
      echo "::error ::${name}: no ${scheme} signature"
      status=1
    fi
  done
  if ! echo "${verify_output}" | grep -qxF 'Number of signers: 1'; then
    echo "::error ::${name}: expected exactly one signer"
    status=1
  fi
  # (the v3.2 signers' lines carry their SDK range, ex. "V3.2 Hybrid PQC Signer: (minSdkVersion=37, ...) certificate")
  cert_sha256="$(echo "${verify_output}" | sed -n -E 's/^V3\.0 Signer: certificate SHA-256 digest: ([0-9a-f]*)$/\1/p')"
  if [ "${cert_sha256}" != "${EXPECTED_SHA256}" ]; then
    echo "::error ::${name}: v3 signer's certificate is ${cert_sha256:-(none)}, not the expected ${EXPECTED_SHA256}"
    status=1
  fi
  pqc_sha256="$(echo "${verify_output}" \
    | sed -n -E 's/^V3\.2 Hybrid PQC Signer: (\(.*\) )?certificate SHA-256 digest: ([0-9a-f]*)$/\2/p')"
  if [ "${pqc_sha256}" != "${EXPECTED_PQC_SHA256}" ]; then
    echo "::error ::${name}: v3.2 ML-DSA signer's certificate is ${pqc_sha256:-(none)}," \
      "not the expected ${EXPECTED_PQC_SHA256}"
    status=1
  fi
  if ! echo "${verify_output}" \
      | grep -qE '^V3\.2 Hybrid Classical Signer: (\(.*\) )?certificate SHA-256 digest: [0-9a-f]{64}$'; then
    echo "::error ::${name}: no v3.2 classical signer"
    status=1
  fi
  if ! python3 "${SCRIPT_DIR}/android_check_signed_apk.py" "${signed}" "${apk}"; then
    status=1
  fi
  if ! "${BUILD_TOOLS}/zipalign" -c -P 16 4 "${signed}" > /dev/null; then
    echo "::error ::${name}: not aligned (16 KB pages for native libraries, 4 bytes otherwise)"
    status=1
  fi
  echo "SHA256: $(sha256sum "${signed}" | cut -d ' ' -f 1)"
  echo "::endgroup::"
done
if [ "${status}" -ne 0 ]; then
  rm -f "${SIGNED_DIR}"/*.apk
  exit 1
fi
