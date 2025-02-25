/*
 * Copyright (C) 2025 Amlogic Corporation.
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

#define LOG_TAG "audio_pid_controller"
// #define LOG_NDEBUG 0

#include <cutils/log.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <pid_controller.h>


int pid_controller_init(struct pid_controller *pid, float p, float i, float d, float max_i, float max_out)
{
    if (pid == NULL) {
        ALOGE("%s(), pid null pointer", __func__);
        return -EINVAL;
    }

    memset(pid, 0, sizeof(*pid));
    pid->kp = p;
    pid->ki = i;
    pid->kd = d;
    pid->max_integral = max_i;
    pid->max_output = max_out;

    return 0;
}

int pid_controller_calc(struct pid_controller *pid, float err)
{
    if (pid == NULL) {
        ALOGE("%s(), pid null pointer", __func__);
        return -EINVAL;
    }

    pid->last_error = pid->error;
    pid->error = err;
    float pout = pid->kp * pid->error;
    float dout = (pid->error - pid->last_error) * pid->kd;

    // integral limiter
    pid->integral += pid->error;
    if (pid->integral > pid->max_integral)
        pid->integral = pid->max_integral;
    else if (pid->integral < -pid->max_integral)
        pid->integral = -pid->max_integral;

    pid->output = pout + dout + pid->integral*pid->ki;

    ALOGD("%s(), err %fms\n", __func__, pid->error);
    ALOGD("%s(), pid pout %f, iout %f, dout %f\n", __func__, pout, pid->integral, dout);
    ALOGD("%s(), pid output %f ppm\n", __func__, pid->output);

    return 0;
}

int pid_controller_reset(struct pid_controller *pid)
{
    if (pid == NULL) {
        ALOGE("%s(), pid null pointer", __func__);
        return -EINVAL;
    }

    pid->error = 0;
    pid->integral = 0;

    return 0;
}

