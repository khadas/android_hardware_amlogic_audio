/*
 *   The confidential and proprietary information contained in this file may
 *   only be used by a person authorized under and to the extent permitted
 *   by a subsisting licensing agreement from the owner.
 *
 *   This entire notice must be reproduced on all copies of this file
 *   and copies of this file may only be made by a person if such person is
 *   permitted to do so under the terms of a subsisting license agreement
 *   from the owner.
 */

 #ifndef _IVA_AUDIO_DLC_COMMON_HPP_
 #define _IVA_AUDIO_DLC_COMMON_HPP_

 /**
  * @brief audio DLC(Dynamic Loudness Control) parameter struct.
  */
  typedef struct
  {
      /**
       * @brief Sampling rate of audio signal, support [16000, 32000, 44100, 48000], default:48000.
       */
      int sample_rate;

      /**
       * @brief number of audio signal channels, support[1, 2, 6(5.1)], default:2.
       */
      int num_channels;

      /**
       * @brief The number of samples per channel in frame processing, default:512.
       * @note  When sample_rate is 16000, set frame_size = 256, otherwise set frame_size = 512.
       *
       */
      int frame_size;

      /**
       * @brief The format of multi-channel input audio signals, interleave or deinterleave, default:1(inteleave mode)
       * @note  0: deinteleave mode
       *        1: inteleave mode
       */
      int in_interleave;

      /**
       * @brief The format of multi-channel output audio signals, interleave or deinterleave, default:1(inteleave mode)
       * @note  0: deinteleave mode
       *        1: inteleave mode
       */
      int out_interleave;

      /**
       * @brief  Target loudness(LUFS), default: -30 LUFS
       * @note   The range of target_loudness is [-34.0, -14.0]
       */
      float target_loudness;
  } aai_iva_dlc_param_t;

 /**
  * @brief audio DLC(Dynamic Loudness Control) input struct.
  */
 typedef struct
 {
     /**
      * @brief Input samples buffer, interleave or deinterleave format saved.
      * @note  Input samples are normalized floating-point numbers.
      */
     float *samples;

     /**
      * @brief The number of samples per channel in frame processing.
      * @note  Ensure that the frame_size is the same as the input parameter structure aai_iva_rc_param_t during initialization.
      */
     int frame_size;

     /**
      * @brief The number of audio signal channels, support[1, 2, 6(5.1)], default:2
      * @note  Ensure that the num_channels is the same as the input parameter structure aai_iva_rc_param_t during initialization.
      */
     int num_channels;
 } aai_iva_dlc_input_t;

 /**
  * @brief audio DLC(Dynamic Loudness Control) output struct
  */
 typedef struct
 {
     /**
      * @brief Output samples buffer, interleave or deinterleave format saved.
      * @note  Output samples are normalized floating-point numbers.
      */
     float *samples;

     /**
      * @brief the number of samples per channel in frame processing
      */
     int frame_size;

     /**
      * @brief number of audio signal channels, support[1, 2, 6(5.1)], default:2
      */
     int num_channels;
 } aai_iva_dlc_output_t;

 /**
  * @brief definition audio DLC(Dynamic Loudness Control) handle.
  */
 typedef void *aai_iva_dlc_handle_t;

 #endif
