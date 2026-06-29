/*
 * Copyright (C) 2021 Amlogic Corporation.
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
#ifndef __AUDIO_TIMER_H__
#define __AUDIO_TIMER_H__

#include <stdint.h>
#include <signal.h>
#include <time.h>

#define MSEC_PER_SEC    1000L
#define USEC_PER_MSEC   1000L
#define NSEC_PER_USEC   1000L
#define NSEC_PER_MSEC   1000000L
#define USEC_PER_SEC    1000000L
#define NSEC_PER_SEC    1000000000LL
#define FSEC_PER_SEC    1000000000000000LL

/* typedefs */
typedef long long            signed64;
typedef unsigned long long  unsigned64;
typedef int                    signed32;
typedef unsigned int        unsigned32;
typedef short                signed16;
typedef unsigned short        unsigned16;
typedef signed char            signed8;
typedef unsigned char        unsigned8;

typedef enum timer_type {
    TIMER_TYPE_NONE = -1,
    TIMER_TYPE_ONE_SHOT = 0,
    TIMER_TYPE_PERIODIC,

    TIMER_TYPE_MAX = 0xf
} t_timer_type;

typedef enum timer_state {
    TIMER_STATE_NONE = -1,
    TIMER_STATE_INACTIVE = 0,
    TIMER_STATE_ACTIVE,

    TIMER_STATE_MAX = 0xf
} t_timer_STATE;

/*
 *@brief
 *define the aml timer.
 */
#define AML_TIMER_ID_NUM (16)
static struct
{
    unsigned int id;
    unsigned int state;
    timer_t timer;
    void *priv_data;
}aml_timer[AML_TIMER_ID_NUM];


#define AML_TIMER_ID_INVALID                  (UINT_MAX)
#define AML_TIMER_ID_1                        (0)
#define AML_TIMER_ID_2                        (1)
#define AML_TIMER_ID_3                        (2)
#define AML_TIMER_ID_4                        (3)

//delay time ms
#define AML_TIMER_DELAY     (3000)
#define AML_TIMER_CONSUME_DATA_DELAY (64)
#define AML_HWSYNC_STREAM_TIMER_NOMS12_RENDER_DELAY (100)
#define AML_HWSYNC_STREAM_TIMER_NOMS12_PAUSE_RENDER_DELAY (160)
#define AML_HWSYNC_STREAM_TIMER_RENDER_DELAY (100)
#define AML_HWSYNC_STREAM_TIMER_RENDER_DELAY2 (300)

typedef void (*func_timer_callback_handler)(union sigval sigv);

void audio_timer_stop(unsigned32 aml_timer_id);
void audio_periodic_timer_start(unsigned32 aml_timer_id, unsigned32 delay_time_ms);
void audio_one_shot_timer_start(unsigned32 aml_timer_id, unsigned32 delay_time_ms);
unsigned32 audio_timer_remaining_time(unsigned32 aml_timer_id);

int aml_audio_timer_create(func_timer_callback_handler cb_handler, void *priv_data);
int aml_audio_timer_delete(unsigned int timer_id);
int aml_audio_all_timer_delete(void);
void *aml_audio_timer_get_priv_data(unsigned int timer_id);

int aml_audio_timer_lock_init(void);
void aml_audio_timer_lock_deinit(void);

//sleep and time function.
int aml_audio_sleep(uint64_t us);
uint64_t aml_audio_get_systime(void);
uint64_t aml_audio_get_systime_ns(void);
struct timespec aml_audio_ns_to_time(uint64_t ns);
int64_t calc_time_interval_us(struct timespec *ts_start, struct timespec *ts_end);
void ts_wait_time(struct timespec *ts, uint32_t time);
bool Stop_watch(struct timespec start_ts, int64_t time);

#endif /* __AUDIO_TIMER_H__ */
