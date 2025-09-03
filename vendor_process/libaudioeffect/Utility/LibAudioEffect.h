/*
 * * Copyright (c) 2014 Amlogic, Inc. All rights reserved.
 * * *
 * This source code is subject to the terms and conditions defined in the
 * * file 'LICENSE' which is part of this source code package.
 * * *
 * Description:
 * */

#ifndef ANDROID_LIBAUDIOEFFECT_H_
#define ANDROID_LIBAUDIOEFFECT_H_

//#if ANDROID_PLATFORM_SDK_VERSION < 29
//#define MODEL_SUM_DEFAULT_PATH "/odm/etc/tvconfig/model/model_sum.ini"
//#define AUDIO_EFFECT_DEFAULT_PATH "/odm/etc/tvconfig/audio/AMLOGIC_AUDIO_EFFECT_DEFAULT.ini"

//#else
#define MODEL_SUM_DEFAULT_PATH "/mnt/vendor/odm_ext/etc/tvconfig/model/model_sum.ini"
#define AUDIO_EFFECT_DEFAULT_PATH "/mnt/vendor/odm_ext/etc/tvconfig/audio/AUDIO_EFFECT.ini"
/*change to default, because all product config file have this model name*/
#define MODEL_NAME_DEFAULT "DEFAULT"
//#endif

#define MODEL_SUM_OTT_DEFAULT_PATH "/vendor/etc/audio_config/model_sum.ini"

int get_model_name_ext(char *model_name, int size);

#endif