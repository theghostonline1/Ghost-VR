/* PS4 PS VR API structures and constants, from the console's own PS4 libraries (Ghidra, see
 * research/decomp) and shadPS4's HLE headers (research/shadps4).
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "agent.h"

/* --- libSceHmd --- */
#define HMD_ERR_NOT_INITIALIZED 0x81110002
#define HMD_ERR_HANDLE_INVALID 0x81110003
#define HMD_ERR_DEVICE_DISCONNECTED 0x81110004
#define HMD_ERR_PARAMETER_NULL 0x81110008
#define HMD_ERR_PARAMETER_INVALID 0x81110009
#define HMD_ERR_ALREADY_INITIALIZED 0x8111000d
#define HMD_STATUS_READY 0

struct hmd_device_information {
  u32 status;
  s32 user_id;
  u8 reserve0[4];
  u32 panel_width, panel_height;
  u16 latency_90hz, latency_120hz;
  u8 hmu_mount;
  u8 reserve1[7];
};

struct hmd_fov {
  float tan_out, tan_in, tan_top, tan_bottom;
};

struct hmd_eye_offset {
  float x, y, z;
  u8 reserve[20];
};

/* one sample of sceHmdGetInertialSensorData (libSceHmd sub_2ea0) */
struct hmd_inertial_sample {
  u64 counter;
  u64 timestamp;
  float accel[3]; /* g */
  float gyro[3];  /* rad/s */
  u8 reserved[0x18];
};

struct hmd_reprojection_resource {
  void *onion_buff;
  void *garlic_buff;
  s32 thread_priority;
  u32 padding;
  u64 cpu_affinity_mask;
  u32 pipe_id;
  u32 queue_id;
  u32 reserved[3];
};

struct hmd_eye_uv {
  float scale_x, scale_y, offset_x, offset_y;
};

/* sceHmdReprojectionStart (validated at libSceHmd 0x1111f0) */
struct hmd_reprojection_param {
  const void *texture[2]; /* sce::Gnm::Texture (GCN T#, 32 bytes) per eye */
  const void *sampler;
  struct hmd_eye_uv uv[2];
  u64 *frame_label;
  u32 latency_us;  /* +0x40: 2512..7000 */
  u32 padding0;
  u64 display_time; /* +0x48: used when time_mode == 1 */
  u32 time_mode;    /* +0x50: 0 relative (latency), 1 absolute */
  u32 padding1;
  u64 flags;        /* +0x58 */
  u64 reserved[4];
};
_Static_assert(sizeof(struct hmd_reprojection_param) == 0x80, "reprojection param");

/* sceHmdReprojectionStartWithOverlay's overlay (libSceHmd 0x111ce0) */
struct hmd_overlay_param {
  const void *texture[2];
  const void *sampler;
  struct hmd_eye_uv uv[2];
  u32 reserved[10];
};

/* sceHmdReprojectionStart2dVr (libSceHmd 0x1126b0) */
struct hmd_2dvr_param {
  const void *texture;
  const void *sampler;
  float screen[4]; /* undecoded */
  u64 *frame_label;
  u32 latency_us;
  u32 pad;
  u64 reserved[4];
};

struct hmd_tracker_state {
  float position[3];
  float orientation[4];
  u32 padding0;
  u64 timestamp;
  u64 sensor_read_system_timestamp;
  u32 user_frame_number;
  u32 padding1;
};

/* --- libSceHmdSetupDialog / CommonDialog --- */
#define CDLG_STATUS_NONE 0
#define CDLG_STATUS_INITIALIZED 1
#define CDLG_STATUS_RUNNING 2
#define CDLG_STATUS_FINISHED 3
struct hmd_setup_dialog_result {
  s32 result; /* 0 = OK */
  u8 reserved[32];
};

/* --- libSceVrTracker --- */
#define VRT_ERR_NOT_INIT 0x81260801
#define VRT_ERR_ALREADY_INITIALIZED 0x81260802
#define VRT_ERR_DEVICE_NOT_REGISTERED 0x81260803
#define VRT_ERR_DEVICE_ALREADY_REGISTERED 0x81260804
#define VRT_ERR_DEVICE_LIMIT 0x81260805
#define VRT_ERR_ARGUMENT_INVALID 0x81260806
#define VRT_ERR_INVALID_DEVICE_HANDLE 0x81260807
#define VRT_DEVICE_HMD 0
#define VRT_DEVICE_DUALSHOCK4 1
#define VRT_DEVICE_MOVE 2
#define VRT_DEVICE_GUN 3
#define VRT_STATUS_NOT_STARTED 0
#define VRT_STATUS_TRACKING 1
#define VRT_STATUS_NOT_TRACKING 2
#define VRT_STATUS_CALIBRATING 3

struct vrt_query_memory_result {
  u32 size;
  u32 onion_size, onion_align;
  u32 garlic_size, garlic_align;
  u32 work_size, work_align;
  u32 reserved[9];
};

struct vrt_pose {
  float px, py, pz;
  u32 r0;
  float qx, qy, qz, qw;
  u32 r1[8];
}; /* 0x40 */

struct vrt_hmd_info {
  struct vrt_pose device_pose, left_eye_pose, right_eye_pose, head_pose;
  u32 rear_tracking_status;
  u32 reserved0[3];
  u64 sensor_read_system_timestamp;
  u32 reserved1[10];
};

struct vrt_get_result_param {
  u32 size;
  s32 handle;
  u32 result_type;
  u32 reserved0;
  u64 prediction_time;
  u32 orientation_type;
  u32 reserved1;
  u32 usage_type;
  u32 user_frame_number;
  u32 debug_marker_type;
  u32 reserved2[2];
};

struct vrt_led_result {
  float x, y, rx, ry;
  u32 reserved[4];
};

struct vrt_result {
  s32 handle;
  u32 connected;
  u32 reserved0[2];
  u64 timestamp;
  u64 device_timestamp;
  u32 recalibrate_necessity;
  u32 playarea_brightness_risk;
  u32 reserved1[2];
  u32 led_color;
  u32 status;
  u32 position_quality;
  u32 orientation_quality;
  float vel[3], acc[3], ang_vel[3], ang_acc[3];
  float camera_orientation[4];
  union {
    struct vrt_hmd_info hmd;
    struct {
      struct vrt_pose device_pose;
      u32 reserved[64];
    } pad; /* DS4, Move and gun alike */
  };
  u32 user_frame_number;
  u32 led_adjustment_status;
  u64 timestamp_of_led_result;
  u32 reserved2[2];
  s32 number_of_led_result[2];
  u32 reserved3[4];
  struct vrt_led_result led[2][16];
};

struct vrt_play_area_warning {
  u32 size; /* 0x40 */
  u32 reserved0[3];
  u8 is_out_of_play_area;
  u8 reserved1[3];
  u32 reserved2[3];
  u8 is_distance_data_valid; /* +0x20 */
  u8 reserved3[3];
  float distance_from_vertical_boundary;   /* +0x24, m */
  float distance_from_horizontal_boundary; /* +0x28, m */
  u32 reserved4[5];
};

/* --- libSceMove --- */
#define MOVE_ERR_NOT_INIT 0x80ee0001
#define MOVE_ERR_ALREADY_INIT 0x80ee0002
#define MOVE_ERR_INVALID_ARG 0x80ee0003
#define MOVE_ERR_INVALID_HANDLE 0x80ee0004
#define MOVE_ERR_MAX_CONTROLLERS 0x80ee0005
#define MOVE_ERR_INVALID_PORT 0x80ee0006
#define MOVE_ERR_ALREADY_OPENED 0x80ee0007
#define MOVE_ERR_FATAL 0x80ee00ff
/* SceMoveButtonData.digitalButtons */
#define MOVE_BTN_SELECT 0x0001
#define MOVE_BTN_T 0x0002
#define MOVE_BTN_MOVE 0x0004
#define MOVE_BTN_START 0x0008
#define MOVE_BTN_TRIANGLE 0x0010
#define MOVE_BTN_CIRCLE 0x0020
#define MOVE_BTN_CROSS 0x0040
#define MOVE_BTN_SQUARE 0x0080
#define MOVE_BTN_INTERCEPTED 0x8000

struct move_device_info {
  float sphere_radius;
  float accelerometer_offset[3];
};

struct move_data {
  float accelerometer[3]; /* g */
  float gyro[3];          /* rad/s */
  u16 buttons, trigger;   /* trigger 0..255 */
  u16 ext_status, ext_digital0, ext_digital1, ext_analog[4];
  u8 ext_custom[5];
  u8 pad;
  s64 timestamp;
  s32 counter;
  float temperature;
};
_Static_assert(sizeof(struct move_data) == 64, "SceMoveData");

/* --- libSceCamera --- */
#define CAM_ERR_PARAM 0x802E0000
#define CAM_ERR_NOT_START 0x802E0006

struct cam_frame_position {
  u32 x, y, xsize, ysize;
};
struct cam_exposure_gain {
  u32 control, exposure, gain, mode;
};
struct cam_white_balance {
  u32 control, red, blue, green;
};
struct cam_gamma {
  u32 control, value;
  u8 reserved[16];
};
struct cam_meta {
  u32 meta_mode;
  u32 format[2][4];
  u64 frame[2];
  u64 timestamp[2];
  u32 device_timestamp[2];
  struct cam_exposure_gain exposure_gain[2];
  struct cam_white_balance white_balance[2];
  struct cam_gamma gamma[2];
  u32 luminance[2];
  float acc_x, acc_y, acc_z;
  u64 vcounter;
  u32 reserved[14];
};
struct cam_frame_data {
  u32 size_this;
  u32 read_mode;
  struct cam_frame_position position[2][4];
  void *frame[2][4];
  u32 frame_size[2][4];
  u32 status[2];
  struct cam_meta meta;
  void *frame_garlic[2][4];
};
struct cam_format {
  u32 level[4];
};
struct cam_config_ext {
  struct cam_format format;
  u32 resolution;
  u32 framerate;
  u32 width, height;
  u32 reserved1;
  void *base_option;
};
struct cam_config {
  u32 size_this;
  u32 type;
  struct cam_config_ext ext[2];
};
struct cam_calibration_element {
  u32 h_vertices, v_vertices, left, right, top, bottom;
  float x_table[1276];
  float y_table[1276];
};
struct cam_calibration_data {
  u32 format_type;
  u32 function_type;
  struct cam_calibration_element data[2];
};

_Static_assert(sizeof(struct hmd_device_information) == 0x20, "hmd info");
_Static_assert(sizeof(struct vrt_pose) == 0x40, "pose");
_Static_assert(sizeof(struct hmd_inertial_sample) == 0x40, "inertial sample");
