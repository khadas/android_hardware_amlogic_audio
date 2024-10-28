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

#ifndef _AML_EQ_PARAM_GEN_H_
#define _AML_EQ_PARAM_GEN_H_

#ifdef __cplusplus
extern "C"  {
#endif
int setpar_eq(double G, double Q, unsigned int fc, unsigned int type, unsigned int band_id);
int setpar_eq_post(double G, double Q, unsigned int fc, unsigned int type, unsigned int band_id);
int setpar_eq_pa1(double G, double Q, unsigned int fc, unsigned int type, unsigned int band_id, int index);
int setpar_eq_acc(double G, double Q, unsigned int fc, unsigned int type, unsigned int band_id, int ch);
int setpar_3D_surround(unsigned int band_id, unsigned int fc, double gain);
int setpar_3D_surround_pa1(unsigned int band_id, unsigned int fc, double gain, int index);
#ifdef __cplusplus
}
#endif

#endif
