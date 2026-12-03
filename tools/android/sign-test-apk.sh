#!/usr/bin/env bash
# Test signing is intentionally ephemeral and separate from production signing.
set -euo pipefail
: "${ANDROID_SDK_ROOT:?}" "${RUNNER_TEMP:?}" "${EXPECTED_SOURCE_COMMIT:?}"
input=${1:?unsigned APK required}
out=${2:?signed APK output required}
expected_sha=${EXPECTED_SOURCE_SHA256:?source artifact checksum required}
[[ "$EXPECTED_SOURCE_COMMIT" =~ ^[0-9a-f]{40}$ && "$expected_sha" =~ ^[0-9a-f]{64}$ ]]
[[ "$(sha256sum "$input" | cut -d' ' -f1)" == "$expected_sha" ]]
buildtools="$ANDROID_SDK_ROOT/build-tools/34.0.0"
for t in aapt zipalign apksigner; do test -x "$buildtools/$t"; done
"$buildtools/aapt" dump badging "$input" > apk-badging.txt
grep -q "^package: name='app.komapaint.koma' " apk-badging.txt
grep -q "^native-code: 'arm64-v8a'$" apk-badging.txt
grep -q "^sdkVersion:'26'$" apk-badging.txt
grep -q "^launchable-activity: name='app.komapaint.koma.KomaPaintActivity'" apk-badging.txt
python3 - "$input" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as z:
    names = z.namelist()
    assert len(names) == len(set(names)), 'duplicate ZIP entries'
    abis = {n.split('/')[1] for n in names if n.startswith('lib/') and n.endswith('.so')}
    assert abis == {'arm64-v8a'}, abis
    platform = [n for n in names if n.startswith('lib/arm64-v8a/') and 'qtforandroid' in n and n.endswith('.so')]
    assert len(platform) == 1, platform
PY
key="$RUNNER_TEMP/komapaint-ephemeral-test-signing.p12"
aligned="$RUNNER_TEMP/komapaint-test-aligned.apk"
trap 'rm -f "$key" "$aligned"' EXIT
umask 077
export KOMAPAINT_TEST_KEY_PASSWORD="$(openssl rand -hex 32)"
# Mask defensively even though credentials are passed via environment, not printed.
echo "::add-mask::$KOMAPAINT_TEST_KEY_PASSWORD"
keytool -genkeypair -keystore "$key" -storetype PKCS12 -alias komapaint-test \
  -keyalg RSA -keysize 3072 -validity 3650 -dname 'CN=KomaPaint Ephemeral Test Key, O=KomaPaint Test' \
  -storepass:env KOMAPAINT_TEST_KEY_PASSWORD -keypass:env KOMAPAINT_TEST_KEY_PASSWORD >/dev/null 2>&1
"$buildtools/zipalign" -p -f 4 "$input" "$aligned"
"$buildtools/apksigner" sign --ks "$key" --ks-key-alias komapaint-test \
  --ks-pass env:KOMAPAINT_TEST_KEY_PASSWORD --key-pass env:KOMAPAINT_TEST_KEY_PASSWORD \
  --out "$out" "$aligned"
unset KOMAPAINT_TEST_KEY_PASSWORD
"$buildtools/zipalign" -c -p 4 "$out"
"$buildtools/apksigner" verify --verbose --print-certs "$out" > apk-signature.txt
cat apk-signature.txt
grep -q 'Verified using v2 scheme.*: true' apk-signature.txt
# Signing/aligning must not change ANY input payload, including the validated
# patched platform library, manifest and Java dex. Only signature entries may be added.
python3 - "$input" "$out" <<'PY'
import hashlib, sys, zipfile

def contents(path):
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        assert len(names) == len(set(names)), 'duplicate ZIP entries'
        def is_signing_entry(n):
            upper = n.upper()
            return upper == 'META-INF/MANIFEST.MF' or (upper.startswith('META-INF/') and
                    upper.endswith(('.SF', '.RSA', '.DSA', '.EC')) and upper.count('/') == 1)
        return {n: hashlib.sha256(z.read(n)).hexdigest() for n in names
                if not n.endswith('/') and not is_signing_entry(n)}
a, b = contents(sys.argv[1]), contents(sys.argv[2])
assert a == b, f'APK payload changed: only-in-source={a.keys()-b.keys()}, only-in-output={b.keys()-a.keys()}, changed={[k for k in a.keys() & b.keys() if a[k] != b[k]]}'
PY
"$buildtools/aapt" dump badging "$out" > signed-apk-badging.txt
cmp apk-badging.txt signed-apk-badging.txt
sha256sum "$out" | tee SHA256SUMS-test.txt
{
  echo "Source commit: $EXPECTED_SOURCE_COMMIT"
  echo "Source run: ${SOURCE_RUN:?}; unsigned source SHA-256: $expected_sha"
  echo 'Build: arm64-v8a, optimized Release native build, ephemeral test signature; NOT production signed.'
  echo 'The ephemeral key is destroyed after signing; this APK may not update an existing installation.'
  cat SHA256SUMS-test.txt apk-signature.txt signed-apk-badging.txt
} > test-apk-provenance.txt
