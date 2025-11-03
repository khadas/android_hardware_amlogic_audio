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

/**
 ** aml_android_utils.c
 **
 ** This program is APIs for get/set android property, get/set sys fs point.
 ** author: shen pengru
 **
 */

#undef  LOG_TAG
#define LOG_TAG "audio_hw_utils_droidutils"
//#define LOG_NDEBUG 0

#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <cutils/log.h>
#include <fcntl.h>
#include <cutils/log.h>
#include <cutils/str_parms.h>
#include <cutils/properties.h>
#include <aml_android_utils.h>
#include <math.h>

/*
 * Android Property
 */
int aml_getprop_bool(const char * path)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;

    ret = property_get(path, buf, NULL);
    if (ret > 0) {
        if (strcasecmp(buf, "true") == 0 || strcmp(buf, "1") == 0)
            return eAML_BOOL_TRUE;
    }

    return eAML_BOOL_FALSE;
}

int aml_getprop_int(const char *path)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;
    int value = 0;

    ret = property_get(path, buf, NULL);
    if (ret > 0) {
        sscanf(buf, "%d", &value);
    }

    return value;
}

int aml_getprop_hex_int(const char *path)
{
    char buf[PROPERTY_VALUE_MAX] = {'\0'};
    int ret = 0;
    int value = 0;

    ret = property_get(path, buf, NULL);
    if (ret > 0) {
        value = strtol(buf, NULL, 0);
    }

    return value;
}

/*
* Linux Sys Fs Set/Get Interface
*/
unsigned long aml_sysfs_get_int (const char *path)
{
    unsigned long val = 0;
    int fd = open (path, O_RDONLY);
    if (fd >= 0) {
        char bcmd[24];
        int read_ret = read (fd, bcmd, sizeof (bcmd));
        if (read_ret < 0) {
            ALOGE("%s:read failed! \n", __func__);
        }
        val = strtoul (bcmd, NULL, 0);
        close (fd);
    } else {
        ALOGE("%s: open %s node failed! return 0, err: %s\n", __func__, path, strerror(errno));
    }

    return val;
}

int aml_sysfs_get_int16(const char *path,unsigned *value)
{
    int fd;
    char valstr[64];
    unsigned  val = 0;

    fd = open(path, O_RDONLY);
    if (fd >= 0) {
        memset(valstr, 0, 64);
        valstr[sizeof(valstr) - 1] = '\0';
        int read_ret = read(fd, valstr, 64 - 1);
        if (read_ret < 0) {
            ALOGE("%s:read failed! \n", __func__);
        }
        close(fd);
    } else {
        ALOGE("%s: unable to open file %s, err: %s\n", __func__, path, strerror(errno));
        return -1;
    }
    if (sscanf(valstr, "0x%x", &val) < 1) {
        ALOGE("%s: unable to get pts from: %s, err: %s\n", __func__, valstr, strerror(errno));
        return -1;
    }
    *value = val;

    return 0;
}

int aml_sysfs_get_str(const char *path, char *buf, int count)
{
    int fd, len;
    int i , j;

    if ( NULL == buf ) {
        ALOGE("buf is NULL");
        return -1;
    }

    if ((fd = open(path, O_RDONLY)) < 0) {
        ALOGE("readSys, open %s error(%s)", path, strerror (errno));
        return -1;
    }

    len = read(fd, buf, count);
    if (len < 0) {
        ALOGE("read %s error, %s\n", path, strerror(errno));
        goto exit;
    }

    for (i = 0, j = 0; i <= len -1; i++) {
        //change '\0' to 0x20(spacing), otherwise the string buffer will be cut off ,if the last char is '\0' should not replace it
        if (0x0 == buf[i] && i < len - 1) {
            buf[i] = 0x20;
        }
        /* delete all the character of '\n' */
        if (0x0a != buf[i]) {
            buf[j++] = buf[i];
        }
    }

    buf[j] = 0x0;

exit:
    close(fd);

    return len;
}

int aml_sysfs_set_str(const char *path, const char *val)
{
    int fd;
    int bytes;

    fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0644);
    if (fd >= 0) {
        bytes = write(fd, val, strlen(val));
        close(fd);
        return 0;
    } else {
        ALOGE("%s: unable to open file %s,err: %s\n", __func__, path, strerror(errno));
    }

    return -1;
}

/*
* Aml private strstr
*/
int aml_strstr(char *mystr,char *substr) {
    int i=0;
    int j=0;
    int score = 0;
    int substrlen = 0;
    int ok = 0;

    substrlen = strlen(substr);
    for (i =0;i < 1024 - substrlen;i++) {
        for (j = 0;j < substrlen;j++) {
            score += (substr[j] == mystr[i+j])?1:0;
        }
        if (score == substrlen) {
            ok = 1;
            break;
        }
        score = 0;
    }

    return ok;
}

uint64_t aml_get_systime_us(void)
{
    struct timespec ts;
    uint64_t sys_time;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    sys_time = (uint64_t)ts.tv_sec * 1000000LL + (uint64_t)ts.tv_nsec / 1000LL;
    return sys_time;
}

/*
 * Returns the supplied value rounded up to the next even multiple of 16
 */
static unsigned int round_to_16_mult(unsigned int size)
{
    return (size + 15) & ~15;   /* 0xFFFFFFF0; */
}

/*
 * Returns the period size based on the supplied sample rate and ro.vendor.audio.usb.period_us
 */
unsigned int aml_usb_reconfig_period_size(unsigned int base_period_size, unsigned int sample_rate, bool isKaraoke)
{
    ALOGD("%s:base_period_size:%d, sample_rate:%d, isKaraoke:%d", __func__, base_period_size, sample_rate, isKaraoke);
    if (0 == base_period_size || 0 == sample_rate) {
        return base_period_size;
    }

    unsigned int period_us = 0;
    if (!isKaraoke) {
        period_us = property_get_int32("ro.vendor.audio.usb.period_us", USB_DEFAULT_PERIOD_US);
    } else {
        period_us = property_get_int32("ro.vendor.audio.usb.karaoke.period_us", USB_KARAOKE_DEFAULT_PERIOD_US);
    }
    unsigned int num_sample_frames = ((uint64_t)sample_rate * period_us) / 1000000;
    if (num_sample_frames < base_period_size) {
        num_sample_frames = base_period_size;
    }
     return round_to_16_mult(num_sample_frames);
}

/*
 * compare float value with fabs
 */
bool is_float_equal(float a, float b)
{
    const float PRECISION = 1e-06;
    return (fabs(a - b) < PRECISION);
}
