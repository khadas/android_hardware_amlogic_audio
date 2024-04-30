
#ifndef VIRTUAL_X_CTRL_H_
#define VIRTUAL_X_CTRL_H_

#include <media/AudioEffect.h>

using namespace android;

//Initialize virtual:X test env before new AudioEffect
int init_virtualx_test_env(int argc, char **argv);

int set_param_from_cmd_line(sp<AudioEffect>& gAudioEffect, int argc, char **argv);

int Virtualx_effect_func(sp<AudioEffect>& gAudioEffect, int paramIndex);

void printf_vx_help(char *name);

//int set_param_for_file_cmd_line(char *line_buf);
int set_param_from_scanf(sp<AudioEffect>& gAudioEffect, int effectIndex);
#endif
