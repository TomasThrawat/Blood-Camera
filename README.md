# Blood Camera

A native Android camera app with its application logic and UI written in **Blood**. There is no Kotlin or Java application layer. A small C23 adapter connects Blood to Android's Camera2 NDK API; the Android window, input handling and Vulkan renderer come from Blood's first-party `ui.android` host.

## App features

- Native camera permission request.
- Live 640×480 camera preview rendered into the Blood UI.
- Photo capture to the app's external files under `Pictures/BloodCamera`, followed by a media scan.
- Front/rear camera switching.
- Capture count and camera error status.
- ARM64 APK target (`arm64-v8a`).

## Build

The GitHub Actions workflow builds the ARM64 release APK on pushes to `main` or on manual dispatch. It installs Blood 0.0.28 and Android NDK 27.2, obtains the matching first-party `ui.android` host sources, builds `libapp.so`, then packages the APK with Gradle 8.9.

To build locally on Linux x86_64 with Java 17, Android SDK/NDK and Clang available:

```sh
sdkmanager "ndk;27.2.12479018" "platforms;android-35" "build-tools;35.0.0"
export ANDROID_NDK_HOME="$ANDROID_SDK_ROOT/ndk/27.2.12479018"
./scripts/build-android.sh
gradle --no-daemon :app:assembleRelease
```

The camera permission is requested at runtime. Photos are written to the app-specific external `Pictures/BloodCamera` directory; Android's media scanner is notified after each capture.
