#pragma once
#include <android/native_activity.h>
#include <stddef.h>
#include <stdint.h>

void blood_camera_set_activity(ANativeActivity *activity);
int32_t blood_camera_open(void);
int32_t blood_camera_capture(void);
int32_t blood_camera_capture_status(void);
int32_t blood_camera_ready(void);
int32_t blood_camera_switch(void);
void blood_camera_close(void);
uint64_t blood_camera_preview(uint8_t *out, size_t capacity);
