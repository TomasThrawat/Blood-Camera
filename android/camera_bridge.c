#define _POSIX_C_SOURCE 200809L
#include "camera_bridge.h"

#include <android/log.h>
#include <camera/NdkCameraCaptureSession.h>
#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <camera/NdkCameraMetadata.h>
#include <media/NdkImage.h>
#include <media/NdkImageReader.h>
#include <jni.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define TAG "BloodCamera"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)
#define PREVIEW_W 640
#define PREVIEW_H 480
#define PREVIEW_BYTES ((size_t)PREVIEW_W * (size_t)PREVIEW_H * 4u)

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static ANativeActivity *g_activity;
static ACameraManager *g_manager;
static ACameraDevice *g_device;
static ACameraCaptureSession *g_session;
static AImageReader *g_preview_reader;
static AImageReader *g_jpeg_reader;
static ACaptureSessionOutputContainer *g_outputs;
static ACaptureSessionOutput *g_preview_output;
static ACaptureSessionOutput *g_jpeg_output;
static ACameraOutputTarget *g_preview_target;
static ACameraOutputTarget *g_jpeg_target;
static ACaptureRequest *g_preview_request;
static uint8_t g_preview_pixels[PREVIEW_BYTES];
static bool g_has_preview;
static bool g_open_requested;
static bool g_permission_requested;
static bool g_front_camera;
static uint64_t g_photo_number;

static JNIEnv *camera_env(bool *attached) {
    *attached = false;
    if (g_activity == NULL || g_activity->vm == NULL) return NULL;
    JNIEnv *env = NULL;
    jint rc = (*g_activity->vm)->GetEnv(g_activity->vm, (void **)&env, JNI_VERSION_1_6);
    if (rc == JNI_EDETACHED) {
        if ((*g_activity->vm)->AttachCurrentThread(g_activity->vm, &env, NULL) != JNI_OK) return NULL;
        *attached = true;
    } else if (rc != JNI_OK) return NULL;
    return env;
}

static void camera_detach(bool attached) {
    if (attached && g_activity != NULL && g_activity->vm != NULL)
        (*g_activity->vm)->DetachCurrentThread(g_activity->vm);
}

static bool camera_has_permission(void) {
    bool attached = false;
    JNIEnv *env = camera_env(&attached);
    if (env == NULL || g_activity == NULL || g_activity->clazz == NULL) return false;
    jclass cls = (*env)->GetObjectClass(env, g_activity->clazz);
    jmethodID check = (*env)->GetMethodID(env, cls, "checkSelfPermission", "(Ljava/lang/String;)I");
    jstring permission = (*env)->NewStringUTF(env, "android.permission.CAMERA");
    jint granted = check != NULL ? (*env)->CallIntMethod(env, g_activity->clazz, check, permission) : -1;
    if (permission != NULL) (*env)->DeleteLocalRef(env, permission);
    if (cls != NULL) (*env)->DeleteLocalRef(env, cls);
    if (granted != 0 && !g_permission_requested) {
        cls = (*env)->GetObjectClass(env, g_activity->clazz);
        jmethodID request = (*env)->GetMethodID(env, cls, "requestPermissions", "([Ljava/lang/String;I)V");
        jclass string_cls = (*env)->FindClass(env, "java/lang/String");
        jobjectArray permissions = (*env)->NewObjectArray(env, 1, string_cls, NULL);
        jstring camera = (*env)->NewStringUTF(env, "android.permission.CAMERA");
        (*env)->SetObjectArrayElement(env, permissions, 0, camera);
        if (request != NULL) (*env)->CallVoidMethod(env, g_activity->clazz, request, permissions, 7041);
        (*env)->DeleteLocalRef(env, camera);
        (*env)->DeleteLocalRef(env, permissions);
        (*env)->DeleteLocalRef(env, string_cls);
        (*env)->DeleteLocalRef(env, cls);
        g_permission_requested = true;
    }
    camera_detach(attached);
    return granted == 0;
}

static void camera_scan_file(const char *path) {
    bool attached = false;
    JNIEnv *env = camera_env(&attached);
    if (env == NULL || g_activity == NULL) return;
    jclass cls = (*env)->FindClass(env, "android/media/MediaScannerConnection");
    jmethodID scan = cls == NULL ? NULL : (*env)->GetStaticMethodID(env, cls, "scanFile",
        "(Landroid/content/Context;[Ljava/lang/String;[Ljava/lang/String;Landroid/media/MediaScannerConnection$OnScanCompletedListener;)V");
    jclass string_cls = (*env)->FindClass(env, "java/lang/String");
    if (scan != NULL && string_cls != NULL) {
        jobjectArray paths = (*env)->NewObjectArray(env, 1, string_cls, NULL);
        jobjectArray types = (*env)->NewObjectArray(env, 1, string_cls, NULL);
        jstring file = (*env)->NewStringUTF(env, path);
        jstring mime = (*env)->NewStringUTF(env, "image/jpeg");
        (*env)->SetObjectArrayElement(env, paths, 0, file);
        (*env)->SetObjectArrayElement(env, types, 0, mime);
        (*env)->CallStaticVoidMethod(env, cls, scan, g_activity->clazz, paths, types, NULL);
        (*env)->DeleteLocalRef(env, file);
        (*env)->DeleteLocalRef(env, mime);
        (*env)->DeleteLocalRef(env, paths);
        (*env)->DeleteLocalRef(env, types);
    }
    if (string_cls != NULL) (*env)->DeleteLocalRef(env, string_cls);
    if (cls != NULL) (*env)->DeleteLocalRef(env, cls);
    camera_detach(attached);
}

static uint8_t clamp_byte(int value) {
    if (value < 0) return 0;
    if (value > 255) return 255;
    return (uint8_t)value;
}

static void preview_image_available(void *context, AImageReader *reader) {
    (void)context;
    AImage *image = NULL;
    if (AImageReader_acquireLatestImage(reader, &image) != AMEDIA_OK || image == NULL) return;
    uint8_t *y = NULL, *u = NULL, *v = NULL;
    int y_len = 0, u_len = 0, v_len = 0;
    int y_row = 0, u_row = 0, v_row = 0, y_px = 0, u_px = 0, v_px = 0;
    int width = 0, height = 0;
    bool ok = AImage_getWidth(image, &width) == AMEDIA_OK && AImage_getHeight(image, &height) == AMEDIA_OK
        && width == PREVIEW_W && height == PREVIEW_H
        && AImage_getPlaneData(image, 0, &y, &y_len) == AMEDIA_OK
        && AImage_getPlaneData(image, 1, &u, &u_len) == AMEDIA_OK
        && AImage_getPlaneData(image, 2, &v, &v_len) == AMEDIA_OK
        && AImage_getPlaneRowStride(image, 0, &y_row) == AMEDIA_OK
        && AImage_getPlaneRowStride(image, 1, &u_row) == AMEDIA_OK
        && AImage_getPlaneRowStride(image, 2, &v_row) == AMEDIA_OK
        && AImage_getPlanePixelStride(image, 0, &y_px) == AMEDIA_OK
        && AImage_getPlanePixelStride(image, 1, &u_px) == AMEDIA_OK
        && AImage_getPlanePixelStride(image, 2, &v_px) == AMEDIA_OK;
    if (ok) {
        pthread_mutex_lock(&g_lock);
        for (int row = 0; row < PREVIEW_H; ++row) {
            for (int col = 0; col < PREVIEW_W; ++col) {
                int yy = y[row * y_row + col * y_px] - 16;
                int uu = u[(row / 2) * u_row + (col / 2) * u_px] - 128;
                int vv = v[(row / 2) * v_row + (col / 2) * v_px] - 128;
                if (yy < 0) yy = 0;
                size_t out = ((size_t)row * PREVIEW_W + (size_t)col) * 4u;
                g_preview_pixels[out] = clamp_byte((298 * yy + 409 * vv + 128) >> 8);
                g_preview_pixels[out + 1] = clamp_byte((298 * yy - 100 * uu - 208 * vv + 128) >> 8);
                g_preview_pixels[out + 2] = clamp_byte((298 * yy + 516 * uu + 128) >> 8);
                g_preview_pixels[out + 3] = 255;
            }
        }
        g_has_preview = true;
        pthread_mutex_unlock(&g_lock);
    }
    AImage_delete(image);
}

static void jpeg_image_available(void *context, AImageReader *reader) {
    (void)context;
    AImage *image = NULL;
    if (AImageReader_acquireNextImage(reader, &image) != AMEDIA_OK || image == NULL) return;
    uint8_t *data = NULL;
    int length = 0;
    if (AImage_getPlaneData(image, 0, &data, &length) == AMEDIA_OK && data != NULL && length > 0 && g_activity != NULL) {
        const char *base = g_activity->externalDataPath != NULL ? g_activity->externalDataPath : g_activity->internalDataPath;
        char dir[1024], path[1200];
        snprintf(dir, sizeof(dir), "%s/Pictures/BloodCamera", base != NULL ? base : "/data/local/tmp");
        mkdir(g_activity->externalDataPath != NULL ? g_activity->externalDataPath : g_activity->internalDataPath, 0700);
        char pictures[1100];
        snprintf(pictures, sizeof(pictures), "%s/Pictures", base != NULL ? base : "/data/local/tmp");
        mkdir(pictures, 0700);
        mkdir(dir, 0700);
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        snprintf(path, sizeof(path), "%s/IMG_%lld_%llu.jpg", dir, (long long)ts.tv_sec, (unsigned long long)++g_photo_number);
        FILE *file = fopen(path, "wb");
        if (file != NULL) {
            size_t written = fwrite(data, 1u, (size_t)length, file);
            fclose(file);
            if (written == (size_t)length) camera_scan_file(path);
            else LOGE("Failed to write complete JPEG");
        } else LOGE("Could not create photo file");
    }
    AImage_delete(image);
}

static void close_camera_locked(void) {
    if (g_session != NULL) { ACameraCaptureSession_stopRepeating(g_session); ACameraCaptureSession_close(g_session); g_session = NULL; }
    if (g_device != NULL) { ACameraDevice_close(g_device); g_device = NULL; }
    if (g_preview_request != NULL) { ACaptureRequest_free(g_preview_request); g_preview_request = NULL; }
    if (g_preview_target != NULL) { ACameraOutputTarget_free(g_preview_target); g_preview_target = NULL; }
    if (g_jpeg_target != NULL) { ACameraOutputTarget_free(g_jpeg_target); g_jpeg_target = NULL; }
    if (g_preview_output != NULL) { ACaptureSessionOutput_free(g_preview_output); g_preview_output = NULL; }
    if (g_jpeg_output != NULL) { ACaptureSessionOutput_free(g_jpeg_output); g_jpeg_output = NULL; }
    if (g_outputs != NULL) { ACaptureSessionOutputContainer_free(g_outputs); g_outputs = NULL; }
    if (g_preview_reader != NULL) { AImageReader_delete(g_preview_reader); g_preview_reader = NULL; }
    if (g_jpeg_reader != NULL) { AImageReader_delete(g_jpeg_reader); g_jpeg_reader = NULL; }
    g_open_requested = false;
    g_has_preview = false;
}

static void session_ready(void *context, ACameraCaptureSession *session) {
    (void)context;
    pthread_mutex_lock(&g_lock);
    g_session = session;
    if (g_device != NULL && g_preview_target != NULL && g_preview_request != NULL) {
        ACaptureRequest *requests[] = { g_preview_request };
        int sequence = 0;
        ACameraCaptureSession_setRepeatingRequest(g_session, NULL, 1, requests, &sequence);
    }
    pthread_mutex_unlock(&g_lock);
}

static void session_closed(void *context, ACameraCaptureSession *session) { (void)context; (void)session; }
static void session_ready_idle(void *context, ACameraCaptureSession *session) { (void)context; (void)session; }
static void device_disconnected(void *context, ACameraDevice *device) { (void)context; (void)device; pthread_mutex_lock(&g_lock); close_camera_locked(); pthread_mutex_unlock(&g_lock); }
static void device_error(void *context, ACameraDevice *device, int error) { (void)context; (void)device; LOGE("Camera device error %d", error); pthread_mutex_lock(&g_lock); close_camera_locked(); pthread_mutex_unlock(&g_lock); }

static void device_opened(void *context, ACameraDevice *device) {
    (void)context;
    pthread_mutex_lock(&g_lock);
    g_device = device;
    if (AImageReader_new(PREVIEW_W, PREVIEW_H, AIMAGE_FORMAT_YUV_420_888, 3, &g_preview_reader) != AMEDIA_OK
        || AImageReader_new(1920, 1080, AIMAGE_FORMAT_JPEG, 2, &g_jpeg_reader) != AMEDIA_OK) {
        LOGE("Could not create camera image readers");
        close_camera_locked();
        pthread_mutex_unlock(&g_lock);
        return;
    }
    AImageReader_ImageListener preview_listener = { .context = NULL, .onImageAvailable = preview_image_available };
    AImageReader_ImageListener jpeg_listener = { .context = NULL, .onImageAvailable = jpeg_image_available };
    AImageReader_setImageListener(g_preview_reader, &preview_listener);
    AImageReader_setImageListener(g_jpeg_reader, &jpeg_listener);
    ANativeWindow *preview_window = NULL, *jpeg_window = NULL;
    AImageReader_getWindow(g_preview_reader, &preview_window);
    AImageReader_getWindow(g_jpeg_reader, &jpeg_window);
    if (preview_window == NULL || jpeg_window == NULL
        || ACaptureSessionOutputContainer_create(&g_outputs) != ACAMERA_OK
        || ACaptureSessionOutput_create(preview_window, &g_preview_output) != ACAMERA_OK
        || ACaptureSessionOutput_create(jpeg_window, &g_jpeg_output) != ACAMERA_OK
        || ACaptureSessionOutputContainer_add(g_outputs, g_preview_output) != ACAMERA_OK
        || ACaptureSessionOutputContainer_add(g_outputs, g_jpeg_output) != ACAMERA_OK
        || ACameraOutputTarget_create(preview_window, &g_preview_target) != ACAMERA_OK
        || ACameraOutputTarget_create(jpeg_window, &g_jpeg_target) != ACAMERA_OK
        || ACameraDevice_createCaptureRequest(g_device, TEMPLATE_PREVIEW, &g_preview_request) != ACAMERA_OK
        || ACaptureRequest_addTarget(g_preview_request, g_preview_target) != ACAMERA_OK) {
        LOGE("Could not configure camera preview session");
        close_camera_locked();
        pthread_mutex_unlock(&g_lock);
        return;
    }
    ACameraCaptureSession_stateCallbacks callbacks = { .context = NULL, .onClosed = session_closed, .onReady = session_ready, .onActive = session_ready_idle };
    camera_status_t rc = ACameraDevice_createCaptureSession(g_device, g_outputs, &callbacks, &g_session);
    if (rc != ACAMERA_OK) LOGE("createCaptureSession failed: %d", rc);
    pthread_mutex_unlock(&g_lock);
}

void blood_camera_set_activity(ANativeActivity *activity) { g_activity = activity; }

int32_t blood_camera_open(void) {
    if (g_device != NULL && g_session != NULL) return 0;
    if (!camera_has_permission()) return -1;
    pthread_mutex_lock(&g_lock);
    if (g_open_requested) { pthread_mutex_unlock(&g_lock); return 0; }
    if (g_manager == NULL) g_manager = ACameraManager_create();
    if (g_manager == NULL) { pthread_mutex_unlock(&g_lock); return -2; }
    ACameraIdList *ids = NULL;
    if (ACameraManager_getCameraIdList(g_manager, &ids) != ACAMERA_OK || ids == NULL || ids->numCameras < 1) {
        pthread_mutex_unlock(&g_lock); return -3;
    }
    const char *chosen = ids->cameraIds[0];
    for (int i = 0; i < ids->numCameras; ++i) {
        ACameraMetadata *metadata = NULL;
        if (ACameraManager_getCameraCharacteristics(g_manager, ids->cameraIds[i], &metadata) == ACAMERA_OK && metadata != NULL) {
            ACameraMetadata_const_entry entry;
            if (ACameraMetadata_getConstEntry(metadata, ACAMERA_LENS_FACING, &entry) == ACAMERA_OK && entry.count > 0) {
                uint8_t facing = entry.data.u8[0];
                if ((g_front_camera && facing == ACAMERA_LENS_FACING_FRONT) || (!g_front_camera && facing == ACAMERA_LENS_FACING_BACK)) chosen = ids->cameraIds[i];
            }
            ACameraMetadata_free(metadata);
        }
    }
    ACameraDevice_StateCallbacks callbacks = { .context = NULL, .onDisconnected = device_disconnected, .onError = device_error, .onOpened = device_opened };
    camera_status_t rc = ACameraManager_openCamera(g_manager, chosen, &callbacks, &g_device);
    ACameraManager_deleteCameraIdList(ids);
    if (rc != ACAMERA_OK) { pthread_mutex_unlock(&g_lock); return -4; }
    g_open_requested = true;
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int32_t blood_camera_capture(void) {
    pthread_mutex_lock(&g_lock);
    if (g_session == NULL || g_device == NULL || g_jpeg_target == NULL) { pthread_mutex_unlock(&g_lock); return -1; }
    ACaptureRequest *request = NULL;
    if (ACameraDevice_createCaptureRequest(g_device, TEMPLATE_STILL_CAPTURE, &request) != ACAMERA_OK
        || ACaptureRequest_addTarget(request, g_jpeg_target) != ACAMERA_OK) {
        if (request != NULL) ACaptureRequest_free(request);
        pthread_mutex_unlock(&g_lock);
        return -2;
    }
    ACaptureRequest_setEntry_i32(request, ACAMERA_JPEG_ORIENTATION, 1, (int32_t[]){ 90 });
    ACaptureRequest *requests[] = { request };
    int sequence = 0;
    camera_status_t rc = ACameraCaptureSession_capture(g_session, NULL, 1, requests, &sequence);
    ACaptureRequest_free(request);
    pthread_mutex_unlock(&g_lock);
    return rc == ACAMERA_OK ? 0 : -3;
}

int32_t blood_camera_switch(void) {
    pthread_mutex_lock(&g_lock);
    close_camera_locked();
    g_front_camera = !g_front_camera;
    pthread_mutex_unlock(&g_lock);
    return blood_camera_open();
}

void blood_camera_close(void) {
    pthread_mutex_lock(&g_lock);
    close_camera_locked();
    if (g_manager != NULL) { ACameraManager_delete(g_manager); g_manager = NULL; }
    pthread_mutex_unlock(&g_lock);
}

uint64_t blood_camera_preview(uint8_t *out, size_t capacity) {
    if (out == NULL || capacity < PREVIEW_BYTES) return 0;
    pthread_mutex_lock(&g_lock);
    if (!g_has_preview) { pthread_mutex_unlock(&g_lock); return 0; }
    memcpy(out, g_preview_pixels, PREVIEW_BYTES);
    pthread_mutex_unlock(&g_lock);
    return PREVIEW_BYTES;
}
