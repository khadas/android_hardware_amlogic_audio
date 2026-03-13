/*
 * Copyright (C) 2017 Amlogic Corporation.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef _AML_ANDROID_UTILS_H_
#define _AML_ANDROID_UTILS_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <math.h>

#define HAL_PARAM_CONNECTING_OUTPUT_DEVICE                          "hal_param_connecting_output_device"
#define BOOT_VIDEO_FIXED_VOLUME_PROPERTY                            "persist.vendor.media.audio.hal.bootvideo.volume"  // db
#define BOOT_VIDEO_FIXED_EXIT_PROPERTY                              "vendor.bootvideo.exit"

typedef enum AML_BOOLEAN_DEFINE {
	eAML_BOOL_FALSE = 0,
	eAML_BOOL_TRUE  = 1,
} eAmlBoolean;

/*
 * Android Property Interface
 */
int aml_getprop_bool(const char *path);
int aml_getprop_int(const char *path);
int aml_getprop_hex_int(const char *path);

/*
 * Sys Fs Interface
 */
unsigned long aml_sysfs_get_int(const char *path);
int aml_sysfs_get_int16(const char *path, unsigned *value);
int aml_sysfs_get_str(const char *path, char *buf, int count);
int aml_sysfs_set_int(const char *path, int value);
int aml_sysfs_set_str(const char *path, const char *value);

/*
 * Others
 */
int aml_strstr(char *mystr,char *substr);
uint64_t aml_get_systime_us(void);

/* reconfig usb period size by vendor property */
#define USB_DEFAULT_PERIOD_US                (5 * 1000)
#define USB_KARAOKE_DEFAULT_PERIOD_US        (10 * 1000)
unsigned int aml_usb_reconfig_period_size(unsigned int base_period_size, unsigned int sample_rate, bool isKaraoke);

/*
 * compare float value with fabs
 */
bool is_float_equal(float a, float b);


static inline float clamp_float(float value) {
    return fmin(fmax(value, -1.f), 1.f);
}

#ifdef __cplusplus
}
#endif

#endif
