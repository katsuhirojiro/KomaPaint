# Android signing: test and production

The CI test APK is a **test-signed**, optimized arm64 build, not a production
release. CI creates a new random key for each run in runner-temporary storage,
signs the already verified APK, and destroys the key. The certificate fingerprint
and the APK checksum are included in its evidence. Future test runs have different
signatures, so Android will reject an update over a differently signed installation.
Do not uninstall an existing copy to work around a signature mismatch without first
safely exporting/backing up its projects and app data: uninstalling can delete
private app data. The signature does not establish device compatibility or verify
strokes on a physical Redmi.

## Permanent release key

A project owner should generate a dedicated release upload/signing key in a
trusted offline environment or managed hardware-backed signing service, using the
algorithm and validity required by their distribution channel. For example, on a
trusted machine, with `/secure/offline` outside the checkout and appropriately
protected, run interactively:

```sh
umask 077
keytool -genkeypair -keystore /secure/offline/komapaint-release.p12 \
  -storetype PKCS12 -alias komapaint-release -keyalg RSA -keysize 4096 \
  -validity 9125
keytool -list -v -keystore /secure/offline/komapaint-release.p12 \
  -alias komapaint-release
```

Enter passwords only at the local interactive prompts; do not put them in the
command or its history. Choose strong, unique passwords and do not use CI test
credentials. Record the public certificate fingerprint and key alias. Encrypt
and securely back up the keystore and recovery information in at least two
separately controlled locations, test recovery, restrict access, and follow an
incident/key-rotation plan. Loss of a signing key can prevent future updates; if
using Google Play App Signing, follow its separate app-signing and upload-key
recovery processes.

Never commit the keystore, private key, passwords, or their unencrypted backups to
the repository, artifacts, issue tracker, or logs. Provision the key to a restricted
release environment using an approved secret manager or hardware signing service;
pass passwords via protected environment/file mechanisms, never command-line literals
or shell tracing. Use Android `zipalign` before `apksigner`, verify signatures and
certificate fingerprints with `apksigner verify --verbose --print-certs`, verify
package identity and ABI, and install/test the exact signed artifact. Preserve the
same trusted production signing identity for subsequent updates. The disposable CI
test key and the unsigned candidate are not a substitute for that release process.
