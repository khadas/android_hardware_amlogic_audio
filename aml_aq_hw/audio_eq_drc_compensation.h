/*
 * Copyright (C) 2018 Amlogic Corporation.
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

#ifndef _AUDIO_EQ_DRC_COMPENSATION_H_
#define _AUDIO_EQ_DRC_COMPENSATION_H_

#include <cutils/str_parms.h>
#include "audio_eq_drc_parser.h"

#ifdef __cplusplus
extern "C" {
#endif

int eq_drc_init(struct eq_drc_data *pdata);
int eq_drc_release(struct eq_drc_data *pdata);
int ext_eq_mode_set(struct eq_drc_data *pdata, int eq_mode, int amp_num);
int fdrc_set_table(struct eq_drc_data *pdata, eEqDrc_Device_Source Source);
int eq_drc_ctl_value_set(int card, int val, char *name);
int set_AQ_parameters(struct audio_hw_device *dev, struct str_parms *parms);
int get_AQ_parameters(const struct audio_hw_device *dev, char *temp_buf, const char *keys);
int aml_get_aed_default_master_volume(struct audio_hw_device *dev, int *master_vol);
int aml_get_aed_master_volume(struct audio_hw_device *dev, int *master_vol);
int aml_set_aed_master_volume(struct audio_hw_device *dev, int master_vol);
int aml_get_aed_default_lrch_volume(struct audio_hw_device *dev, int *lch_volume, int *rch_volume);
int aml_get_aed_lrch_volume(struct audio_hw_device *dev, int *lch_volume, int *rch_volume);
int aml_set_aed_lrch_volume(struct audio_hw_device *dev, int lch_volume, int rch_volume);
int eq_drc_set_eq_param(void *eqData, bool is_eq_enable);

#ifdef __cplusplus
}
#endif
#endif
