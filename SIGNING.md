# Android release signing

This repository signs release APKs with GitHub Actions. The private keystore is not stored in this repository.

## Required repository secrets

Open **Settings → Secrets and variables → Actions** and create these repository secrets:

- `BLOOD_CAMERA_KEYSTORE_BASE64`: the complete one-line contents of `BLOOD_CAMERA_KEYSTORE_BASE64.txt` from the private signing kit.
- `BLOOD_CAMERA_STORE_PASSWORD`: the store password from `BLOOD_CAMERA_SIGNING_INFO.txt`.
- `BLOOD_CAMERA_KEY_ALIAS`: `blood-camera-release`.
- `BLOOD_CAMERA_KEY_PASSWORD`: the key password from `BLOOD_CAMERA_SIGNING_INFO.txt`.

Do not commit the keystore, its Base64 representation, or passwords to Git.

## Build and publish

After all four secrets are configured, open **Actions → Android APK → Run workflow**. Keep **Publish a GitHub Release** enabled and use tag `v2.0.1`.

The workflow builds the ARM64 APK, verifies its Android signature, uploads the workflow artifact, and publishes the APK as a GitHub Release asset.

## Important

Keep the original PKCS12 keystore and its passwords in a secure private backup. All future updates for this application must use the same signing key or Android will not accept them as updates.
