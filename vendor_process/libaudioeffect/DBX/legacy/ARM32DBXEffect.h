// Copyright � 2019 THAT Corporation.  All Rights Reserved.
// Header file for libDBXeffect.so.


#ifndef DBX_EFFECT_H
#define DBX_EFFECT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int64_t     I64;
typedef uint64_t    U64;
typedef int32_t     I32;
typedef uint32_t    U32;
typedef int16_t     I16;
typedef uint16_t    U16;
typedef int8_t      I8;
typedef uint8_t     U8;

#define CHAN_LR 	0
#define CHAN_SUB 	1

/***********************************************************************************************************************

 The following functions must be used to create, initialize, configure, run and destroy the dbx-tv effect.

************************************************************************************************************************/

/// Call this function to create an instance of dbx-tv effect.
/// @returns the pointer to the created effect instance. Pass this pointer to the other API functions.
void* DBXEffectCreate(void);

/// Call this function to destroy the effect instance and free up the memory.
/// @param vpdbx_decinfo Pointer to the effect instance to be destroyed.
void DBXEffectDestroy(void* vpdbx_decinfo);

/// This function sets the provided profile on the effect.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// @param TSonProfile is the Total Sonics profile.
/// There are ten (10) TSonProfiles 0-9. Default TSonProfile is 0. A TSonProfile of 10 turns Total Sonics OFF.
/// If TSonProfile is set to -1 then all dbx-tv processing is bypassed (disabled). When TSonProfile = -1, the parameters
/// TVolProfile and TSurProfile have no effect.
/// If TSonProfile is -2 all dbx-tv processing is enabled in the previously configured Total Sonics, Total Volume, and
/// Total Surround states. When TSonProfile = -2, the parameters TVolProfile and TSurProfile have no effect.
/// @param TVolProfile is the Total Volume profile.
/// There are two (2) TVolProfiles 0 (Normal mode) and 1 (Night mode). A TVolProfile value of 2 turns Total Volume OFF.
/// @param TSurProfile is the Total Surround profile.
/// There are two (2) TSurProfiles 0 (Wide) and 1(Full).  A TSurProfile value of 2 turns Total Surround OFF.
/// This command must be supported via Debug port commands:
void DBXEffectSetProfile(void* vpdbx_decinfo, I32 TSonProfile, I32 TVolProfile, I32 TSurProfile);

/// Processes the given floating-point audio samples through the effect.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// The input and output buffer can be the same.
///  A single call to this function shall not contain more than 512 samples per channel
/// (total of 4096 bytes = 512 samples * 2 ch * 4 bytes / word).
/// @param inBuffer Pointer to the buffer containing interleaved PCM audio samples for the left and right channel encoded
///     in 32-bit floating point format. It is assumed that the floating point sample values vary from +1 to -1.
/// @param outBuffer Pointer to the buffer containing interleaved PCM audio samples for the left and right channel encoded
///     in 32-bit floating point format.
/// @param subOutBuffer Pointer to the buffer containing the single channel subwoofer output data.  This single channel buffer
///     will be half the length of the 2-channel outbuffer.  If the sub channel is not used, a NULL pointer can be passed.
/// @param size Size of inbuffer or outbuffer in bytes. The maximum size is 4096 (4096 byte input buffer and 4096 output buffer).
void DBXEffectProcessFloat(void* vpdbx_decinfo, float *inBuffer, float *outBuffer, float *subOutBuffer, U32 size);

/// This function processes the given integer audio samples through the effect.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// The input and output buffer can be the same.
///  A single call to this function shall not contain more than 512 samples per channel
/// (total of 4096 bytes = 512 samples * 2 ch * 4 bytes / word).
/// @param inBuffer Pointer to the buffer containing interleaved PCM audio samples for the left and right channel encoded
///     in 32-bit fixed point format. Samples are twos-complement Q31 format with one sign bit and 31 magnitude bits.
/// @param outBuffer Pointer to the buffer containing interleaved PCM audio samples for the left and right channel encoded
///     in fixed point format.
/// @param subOutBuffer Pointer to the buffer containing the single channel subwoofer output data.  This single channel buffer
///     will be half the length of the 2-channel outbuffer.  If the sub channel is not used, a NULL pointer can be passed.
/// @param size Size of inbuffer or outbuffer in bytes. The maximum size is 4096 (4096 byte input buffer and 4096 output buffer).
/// @returns a 1 if audio processing is in production mode and a 0 sample mode. In sample mode the audio output will be
/// muted for the last 10 seconds of each continuous hour of operation.
U32 DBXEffectProcess32(void* vpdbx_decinfo, I32 *inBuffer, I32 *outBuffer, I32 *subOutBuffer, U32 size);

/// This function provides the ability change the DSP presets for a particular device. It utilizes a tuning file dbx-tv_Presets.h
/// that is created by the dbx-tv tuning tool.
/// @param filename Full pathname of the tuning file.
/// @returns 0 if successful.
int DBXEffectTune(char *filename);

/// This function initializes dbx-tv memory.  When initializing dbx-tv, there should be no audio present at the input of dbx-tv
/// processing.  The input should be muted.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// @returns the MAC address of the device.
U64 DBXInitialize(void* vpdbx_decinfo);

/// This function resets dbx processing.
/// @param vpdbx_decinfo Pointer to the effect instance.
void DBXReset(void* vpdbx_decinfo);


/// This function writes the system volume control setting to dbx-tv processing. The host must write the new system volume
/// control setting when the listener adjusts the volume.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// @param Value is the system volume control setting encoded in dB with a Q8 format. In this case, Q8 refers to 8 bits to the
/// right of the decimal point.
/// @param VCPosition defines the position of the user volume control. 0 = after dbx-tv processing, 1 = before dbx-tv processing
/// Example1: System volume control is set to -10 dB. Q8 representation is (-10)(256) = -2560 = 0xFFFFF600.
/// Example2: System volume control is set to -3 dB.  Q8 representation is (-3)(256) = -768 = 0xFFFFFD00.
void DBXWriteVCF(void* vpdbx_decinfo, I32 Value, I32 VCPosition);

/// Writes the software key that enables dbx-tv processing to function in production mode.  If the proper key is
/// not written, dbx-tv will mute the audio output for 10 seconds of each hour.
/// Once the proper key is provided the mute will be turned off.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// @param Value is the software key.
void DBXWriteSWKey(void* vpdbx_decinfo, U64 Value);

/// Mutes the dbx output for 500 msec.
void DBXMute(void* vpdbx_decinfo);

/// This function verifies that the MAC address is in a valid range.
/// If the MAC address is valid the mute is turned off.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// @param LicensedMACs is a pointer to an array containing the range of licensed MACs. This array will be in a header (.h)
/// file provided by THAT Corporation. If a tuning file containing a LicensedMACs array has been loaded using
/// DBXEffectTune(), passing a NULL pointer will cause that array to be used.
/// It returns a "1" if the MAC is valid and a "0" if the MAC is invalid.
/// @returns a "1" if the MAC is valid and a "0" if the MAC is invalid.
U32 DBXVerifyMAC(void* vpdbx_decinfo, U64* LicensedMACs);


/***********************************************************************************************************************

 The following functions must be supported via a debug port interface (USB).
 NOTE: DBXEffectSetProfile must also be supported by the debug port.

************************************************************************************************************************/

/// @returns the dbx-tv library version.
char *DBXVersion(void);

/// This function reads the individual dbx-tv parameters.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// @param Index is the parameter index. There are 137 parameters. Index can range from 0 to 136.
/// @param Channel is the channel index. 0 = Left/Right, 1 = Sub
/// @returns the value of the specified parameter
U32 DBXReadParam(void* vpdbx_decinfo, U32 Index, U32 Channel);

/// This function writes the individual dbx-tv parameters.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// @param Index is the parameter index. There are 137 parameters. Index can range from 0 to 136.
/// @param Value is the value to write to the specified Index.
/// @param Channel is the channel index. 0 = Left/Right, 1 = Sub
void DBXWriteParam(void* vpdbx_decinfo, U32 Index, I32 Value, U32 Channel);

/// This function reads the individual dbx-tv coefficients.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// @param Index is the coefficient index. There are 185 coefficients. Index can range from 0 to 184.
/// @param Channel is the channel index. 0 = Left/Right, 1 = Sub
/// @returns the value of the specified coefficient
U32 DBXReadCoeff(void* vpdbx_decinfo, U32 Index, U32 Channel);

/// This function writes the individual dbx-tv coefficients.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// @param Index is the coefficient index. There are 185 coefficients. Index can range from 0 to 184.
/// @param Value is the value to write to the specified Index.
/// @param Channel is the channel index. 0 = Left/Right, 1 = Sub
void DBXWriteCoeff(void* vpdbx_decinfo, U32 Index, I32 Value, U32 Channel);

/// Reads the parameters or coefficients for a given preset.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// @param PresetType
///  0 = Total Sonics
///  1 = Total Volume
///  2 = Total Surround
///
/// @param ModeIndex is the index of the configuration or tuning.  For example, Total Volume Normal is typically 0 and Night is typically 1
/// 0 to 9 for Total Sonics
/// 0 to 1 for Total Volume
/// 0 to 1 for Total Surround
///
/// @param ParamOrCoeff
///  0 = parameter
///  1 = coefficient
///
/// @param Index is the address of the parameter or coefficient
///
/// @param Channel
/// 0 = Left/Right Channels
/// 1 = Sub Channel
/// @returns the data read
///
U32 DBXReadPreset(void* vpdbx_decinfo, U32 PresetType, U32 ModeIndex, U32 ParamOrCoeff, U32 Index, U32 Channel);

/// Writes the parameters or coefficients for a given preset.
/// @param vpdbx_decinfo Pointer to the effect instance.
/// @param PresetType
///  0 = Total Sonics
///  1 = Total Volume
///  2 = Total Surround
///
/// @param ModeIndex is the index of the configuration or tuning.  For example, Total Volume Normal is typically 0 and Night is typically 1
/// 0 to 9 for Total Sonics
/// 0 to 1 for Total Volume
/// 0 to 1 for Total Surround
///
/// @param ParamOrCoeff
///  0 = parameter
///  1 = coefficient
///
/// @param Index is the address of the parameter or coefficient
///
/// @param Value is the data to be written.
///
/// @param Channel
/// 0 = Left/Right Channels
/// 1 = Sub Channel
///
void DBXWritePreset(void* vpdbx_decinfo, U32 PresetType, U32 ModeIndex, U32 ParamOrCoeff, U32 Index, I32 Value, U32 Channel);


/// Type for storing function pointer to DBXEffectCreate().
typedef void* DBXEffectCreateTy(void);
/// Type for storing function pointer to DBXEffectDestroy().
typedef void DBXEffectDestroyTy(void* pdbx_decinfo);
/// Type for storing function pointer to DBXEffectSetProfile().
typedef void DBXEffectSetProfileTy(void* pdbx_decinfo, I32 TSonProfile, I32 TVolProfile, I32 TSurProfile);
/// Type for storing function pointer to DBXEffectProcessFloat().
typedef void DBXEffectProcessFloatTy(void* pdbx_decinfo, float *inBuffer, float *outBuffer, float *subOutBuffer, U32 size);
/// Type for storing function pointer to DBXEffectTune().
typedef U32 DBXEffectProcess32Ty(void* pdbx_decinfo, I32 *inBuffer, I32 *outBuffer, I32 *subOutBuffer, U32 size);
/// Type for storing function pointer to DBXEffectTune().
typedef int DBXEffectTuneTy(char *filename);
/// Type for storing function pointer to DBXInitialize().
typedef U64 DBXInitializeTy(void* pdbx_decinfo);
/// Type for storing function pointer to DBXReset().
typedef void DBXResetTy(void* pdbx_decinfo);
/// Type for storing function pointer to DBXVersion().
typedef char* DBXVersionTy(void);
/// Type for storing function pointer to DBXReadParam().
typedef U32 DBXReadParamTy(void* vpdbx_decinfo, U32 Index, U32 Channel);
/// Type for storing function pointer to DBXWriteParam().
typedef void DBXWriteParamTy(void* vpdbx_decinfo, U32 Index, I32 Value, U32 Channel);
/// Type for storing function pointer to DBXReadCoeff().
typedef U32 DBXReadCoeffTy(void* vpdbx_decinfo, U32 Index, U32 Channel);
/// Type for storing function pointer to DBXWriteCoeff().
typedef void DBXWriteCoeffTy(void* vpdbx_decinfo, U32 Index, I32 Value, U32 Channel);
/// Type for storing function pointer to DBXReadPreset().
typedef U32 DBXReadPresetTy(void* vpdbx_decinfo, U32 PresetType, U32 ModeIndex, U32 ParamOrCoeff, U32 Index, U32 Channel);
/// Type for storing function pointer to DBXWritePreset().
typedef void DBXWritePresetTy(void* vpdbx_decinfo, U32 PresetType, U32 ModeIndex, U32 ParamOrCoeff, U32 Index, I32 Value, U32 Channel);
/// Type for storing function pointer to DBXWriteVCF().
typedef void DBXWriteVCFTy(void* vpdbx_decinfo, I32 Value, I32 VCPosition);
/// Type for storing function point for DBXWriteSWKey().
typedef void DBXWriteSWKeyTy(void* vpdbx_decinfo, U64 Value);
/// Type for storing function pointer to DBXMute().
typedef void DBXMuteTy(void* vpdbx_decinfo);
/// Type for storing function pointer to DBXSetMACPointer()
typedef U32 DBXVerifyMACTy(void* vpdbx_decinfo, U64* LicensedMACs);

#ifdef __cplusplus
}
#endif

#endif

