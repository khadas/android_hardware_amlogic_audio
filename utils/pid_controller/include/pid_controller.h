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

#ifndef __PID_CONTROLLER_H__
#define __PID_CONTROLLER_H__

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * A Proportional-Integral-Derivative (PID) controller is a feedback control loop mechanism widely used to regulate various process variables like temperature, pressure, and flow.
 * It combines proportional, integral, and derivative control actions to achieve precise and stable control.
 */
/**
 * Proportional Control: Adjusts the output based on the current error (difference between the desired and actual value).
 * Integral Control: Addresses steady-state errors by integrating the error over time, gradually reducing the deviation from the setpoint.
 * Derivative Control: Responds to the rate of change of the error, providing anticipatory control to dampen oscillations and improve stability.
 */
struct pid_controller {
    float kp, ki, kd;
    float error, last_error;
    float integral;
    float max_integral;
    float output;
    float max_output;
};

/**
 * @brief pid_controller_init
 *
 * init PID controller with parameters and limiters
 *
 * @param pid - PID instance
 * @param p - Proportional control
 * @param i - Integral control
 * @param d - Derivative control
 * @param max_i - Integral control limiter
 * @param max_out - output value limiter
 * @return 0 success, negative fail
 */
int pid_controller_init(struct pid_controller *pid, float p, float i, float d, float max_i, float max_out);

/**
 * @brief pid_controller_calc
 *
 * Calculate pid output with latest err
 *
 * @param pid - PID instance
 * @param err - latest err = (actual process value - desired setpoint)
 * @return 0 success, negative fail. PID output value is pid->output
 */
int pid_controller_calc(struct pid_controller *pid, float err);

/**
 * @brief pid_controller_reset
 *
 * reset pid state to init value
 *
 * @param pid - PID instance
 * @return 0 success, negative fail
 */
int pid_controller_reset(struct pid_controller *pid);

#ifdef __cplusplus
}
#endif

#endif
