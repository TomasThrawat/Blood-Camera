# Blood Camera

An Android camera app with a Blood-powered core and a thin Android camera integration layer.

## Project status

This repository is the initial Android project scaffold. The Android framework owns camera permission, preview, and image capture through CameraX; the app's reusable capture-policy logic is kept in Blood. Android framework integration cannot be implemented by Blood alone because camera access is provided by Android APIs.

## Build

Requires JDK 17 and Android SDK (API 35). Open this project in Android Studio and build the `app` debug variant. The first build downloads the Android Gradle and CameraX dependencies.

## Permissions

Camera permission is requested at runtime. Images are saved through Android MediaStore; no network permission is requested.
