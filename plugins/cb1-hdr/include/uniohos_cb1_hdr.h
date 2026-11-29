/* SPDX-License-Identifier: GPL-2.0-or-later */
/* dijun XRING O1 ARM64 CB1 Dual-Layer dynamic HDR (ETSI GS CCM 001) Engine + Dual HDR Sink API
 * Target: XRING O1 ARM64 (PAC+BTI) + Immortalis-G925 MC16 (ESSL 3.10)
 *         + xring-drm DSI-1 (P010/AB30 Peak HDR 3200 nits) + DP-1 (TV-Led / LLDV)
 */
#ifndef UNIOHOS_CB1_HDR_H
#define UNIOHOS_CB1_HDR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <libavutil/dovi_meta.h>
#include <libavutil/mem.h>
#include <libplacebo/colorspace.h>
#include "dvbridge_core.h"
#include "dvbridge_policy.h"
#include "cb1_circuit.h"
#include "cb1_cmv40.h"
#include "cb1_master_ipt.h"
#include "cb1_master_reference.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UNIOHOS_CB1_HDR_TAG "uniohos-cb1-hdr-v0.1.0"
#define UNIOHOS_CB1_HDR_API_VERSION 2u

/* FourCC constants matching xring-drm dpu_format.c */
#define DIJUN_DRM_FORMAT_P010        0x30313050u /* 'P','0','1','0' */
#define DIJUN_DRM_FORMAT_ABGR2101010 0x30334241u /* 'A','B','3','0' */
#define DIJUN_DRM_FORMAT_XRGB8888    0x34325258u /* 'X','R','2','4' */
#define DIJUN_DRM_FORMAT_ABGR8888    0x34324241u /* 'A','B','2','4' */

/* mi_disp.h UAPI constants (xring-modules/drivers/display/dpu/mi_disp/mi_disp.h) */
#define DIJUN_MI_DISP_PRIMARY            0u
#define DIJUN_MI_DISP_FLAG_BLOCK         0x0000u
#define DIJUN_MI_DISP_FLAG_NONBLOCK      0x0001u
#define DIJUN_DISP_FEATURE_PEAK_HDR_MODE 27u
#define DIJUN_DISP_FEATURE_DYN_HDR_STATUS  34u

/* xring_dpu_color.h DP HDR constants */
#define DIJUN_DP_EOTF_TRADITIONAL_GAMMA_SDR (1u << 0)
#define DIJUN_DP_EOTF_TRADITIONAL_GAMMA_HDR (1u << 1)
#define DIJUN_DP_EOTF_PQ                    (1u << 2)
#define DIJUN_DP_EOTF_HLG                   (1u << 3)

#define DIJUN_DP_STATIC_METADATA_TYPE_1     (1u << 0)

#define DIJUN_DP_COLORIMETRY_BT601          (1u << 0)
#define DIJUN_DP_COLORIMETRY_BT709          (1u << 1)
#define DIJUN_DP_COLORIMETRY_BT2020         (1u << 2)
#define DIJUN_DP_COLORIMETRY_ADOBE_RGB      (1u << 3)
#define DIJUN_DP_COLORIMETRY_DCIP3          (1u << 4)

#define DIJUN_DP_META_TYPE_STATIC           0u
#define DIJUN_DP_META_TYPE_DYNAMIC_HDR10P   1u
#define DIJUN_DP_META_TYPE_DYNAMIC_RPU    2u /* Userspace descriptor for DP dynamic HDR SDP/VSIF */
#define DIJUN_DP_MAX_METADATA_SIZE          128u

/* CTA-861 VSIF IEEE Registration Identifier OUI = 0x00D046 (LSB-first on wire: 0x46, 0xD0, 0x00) */
#define DIJUN_RPU_VSIF_OUI_0              0x46u
#define DIJUN_RPU_VSIF_OUI_1              0xD0u
#define DIJUN_RPU_VSIF_OUI_2              0x00u

typedef enum dijun_chroma_loc {
    DIJUN_CHROMA_LEFT     = 0,
    DIJUN_CHROMA_TOP_LEFT = 1,
} dijun_chroma_loc_t;

typedef enum dijun_sink_mode {
    DIJUN_SINK_OLED_HDR10_PEAK_3200 = 0,
    DIJUN_SINK_DP_TV_LED_TUNNEL     = 1,
    DIJUN_SINK_DP_LLDV              = 2,
} dijun_sink_mode_t;

typedef enum dijun_hdr_profile {
    DIJUN_HDR_PROFILE_UNKNOWN = 0,
    DIJUN_HDR_PROFILE_5       = 5,  /* Single-layer IPT-PQ-C2 full-range */
    DIJUN_HDR_PROFILE_7_MEL   = 70, /* Dual-layer 10-bit MEL (disable_residual=1) */
    DIJUN_HDR_PROFILE_7_FEL   = 71, /* Dual-layer 12-bit Full FEL (BL + EL + NLQ) */
    DIJUN_HDR_PROFILE_8_1     = 81, /* Single-layer PQ HDR10 cross-compatible */
    DIJUN_HDR_PROFILE_8_4     = 84, /* Single-layer HLG ARIB STD-B67 + OOTF cross-compatible */
} dijun_hdr_profile_t;

/* Mirrors mi_disp.h: struct disp_base + struct disp_feature_req */
typedef struct dijun_mi_disp_base {
    uint32_t flag;
    uint32_t disp_id;
} dijun_mi_disp_base_t;

typedef struct dijun_mi_disp_feature_req {
    dijun_mi_disp_base_t base;
    uint32_t feature_id;
    int32_t  feature_val;
    uint32_t tx_len;
    uint64_t tx_ptr;
    uint32_t rx_len;
    uint64_t rx_ptr;
} dijun_mi_disp_feature_req_t;

/* Mirrors xring_dpu_color.h: struct dp_hdr_static_metadata (__aligned(8)) */
typedef struct dijun_dp_hdr_static_metadata {
    uint32_t eotf;
    uint32_t static_metadata_type;
    uint16_t display_primaries_red_x;
    uint16_t display_primaries_red_y;
    uint16_t display_primaries_green_x;
    uint16_t display_primaries_green_y;
    uint16_t display_primaries_blue_x;
    uint16_t display_primaries_blue_y;
    uint16_t white_point_x;
    uint16_t white_point_y;
    uint16_t max_display_luminance;
    uint16_t min_display_luminance;
    uint16_t max_cll;
    uint16_t max_fall;
} __attribute__((aligned(8))) dijun_dp_hdr_static_metadata_t;

/* Mirrors xring_dpu_color.h: struct dp_hdr_dynamic_metadata (__aligned(8)) */
typedef struct dijun_dp_hdr_dynamic_metadata {
    uint8_t  data[DIJUN_DP_MAX_METADATA_SIZE];
    uint32_t size;
} __attribute__((aligned(8))) dijun_dp_hdr_dynamic_metadata_t;

/* Mirrors xring_dpu_color.h: struct dp_hdr_metadata (__aligned(8)) */
typedef struct dijun_dp_hdr_metadata {
    uint32_t colorimetry;
    uint32_t type;
    void    *buffer;
    uint32_t size;
} __attribute__((aligned(8))) dijun_dp_hdr_metadata_t;

/* 4:2:0 planar 8/10-bit frame (decoded BL or EL) */
typedef struct dijun_hdr_frame_420 {
    uint32_t width;      /* even */
    uint32_t height;     /* even */
    uint8_t  bit_depth;  /* 8 or 10 */
    dijun_chroma_loc_t chroma_loc;
    const uint16_t *y;   /* width * height, LSB-aligned codes 0..(2^bit_depth - 1) */
    const uint16_t *cb;  /* (width/2) * (height/2) */
    const uint16_t *cr;  /* (width/2) * (height/2) */
} dijun_hdr_frame_420_t;

/* Reconstructed 10/12-bit 4:2:2 source-domain buffer (Y full-res, Cb/Cr 4:2:2 half-width full-height) */
typedef struct dijun_hdr_reconstructed_422 {
    uint32_t width;
    uint32_t height;
    uint8_t  bit_depth;  /* 10 or 12 */
    bool     is_profile5_ipt;
    uint16_t *y;         /* width * height */
    uint16_t *cb;        /* (width/2) * height */
    uint16_t *cr;        /* (width/2) * height */
    bool     is_profile84_hlg_converted;
} dijun_hdr_reconstructed_422_t;

/* CMv2.9 / CMv4.0 dynamic tone mapping parameters */
typedef struct dijun_hdr_tonemap_cfg {
    double target_peak_nits;  /* e.g. 3200.0 for dijun OLED Peak HDR, or 1000.0 for DP LLDV */
    double target_black_nits; /* 0.0 for OLED */
    enum dvbridge_gamut target_gamut;
    bool   enable_cmv29_l2;
    bool   enable_cmv40_l3_l8;
} dijun_hdr_tonemap_cfg_t;

/* Output descriptor for OLED Peak HDR 10-bit P010 + AB30 */
typedef struct dijun_oled_hdr_output {
    uint32_t width;
    uint32_t height;
    uint32_t p010_fourcc;       /* DIJUN_DRM_FORMAT_P010 */
    uint32_t p010_stride_bytes; /* width * 2 */
    uint16_t *p010_y;           /* width * height, MSB-aligned (code << 6) */
    uint16_t *p010_uv;          /* width * (height/2), interleaved Cb, Cr MSB-aligned (code << 6) */
    uint32_t ab30_fourcc;       /* DIJUN_DRM_FORMAT_ABGR2101010 */
    uint32_t *ab30_pixels;      /* width * height, optional (NULL to skip) */
    dijun_mi_disp_feature_req_t peak_hdr_req;
    dijun_mi_disp_feature_req_t dyn_hdr_status_req;
    dijun_dp_hdr_static_metadata_t cta861_static_hdr;
    double   effective_peak_nits;
    double   effective_scene_max_nits;
    double   effective_scene_avg_nits;
    bool     cmv40_active;
} dijun_oled_hdr_output_t;

/* Output descriptor for DP Alt-Mode TV-Led RGB8 Tunnel / LLDV */
typedef struct dijun_dp_tunnel_output {
    uint32_t width;
    uint32_t height;
    dijun_sink_mode_t mode;
    uint32_t fourcc;             /* DIJUN_DRM_FORMAT_XRGB8888 */
    uint32_t stride_bytes;       /* width * 4 */
    uint32_t *rgb8_pixels;       /* width * height, 0xFF000000 | (R<<16) | (G<<8) | B */
    uint32_t packet_count;       /* 1..5 ETSI GS CCM 001 128B packets embedded */
    uint8_t  vsif_payload[31];   /* CTA-861 CTA-861 Vendor-Specific InfoFrame (IEEE OUI 0x00D046) */
    uint32_t vsif_len;
    dijun_dp_hdr_static_metadata_t  static_meta;
    dijun_dp_hdr_dynamic_metadata_t dynamic_meta;
    dijun_dp_hdr_metadata_t         drm_hdr_meta;
} dijun_dp_tunnel_output_t;

/* ---- Core Identity & ETSI GS CCM 001 V1.1.1 Integer Reconstruction API ---- */

const char *dijun_cb1_version_tag(void);
const char *dijun_cb1_engine_string(void);

uint16_t dijun_cb1_reshape_component(const struct pl_cb1_dovi_reference *ref,
                                     int component,
                                     const uint16_t bl_codes[3]);

int32_t dijun_cb1_nlq_residual(const struct pl_cb1_dovi_reference *ref,
                               int component,
                               uint16_t el_code);

uint16_t dijun_cb1_reconstruct_sample(uint16_t prediction,
                                      int32_t residual,
                                      uint8_t output_depth);

bool dijun_cb1_reconstruct_fel_frame(const AVDOVIMetadata *metadata,
                                     size_t metadata_bytes,
                                     const dijun_hdr_frame_420_t *bl,
                                     const dijun_hdr_frame_420_t *el,
                                     dijun_hdr_reconstructed_422_t *out);

/* ---- P010 Hardware Buffer Unpack/Pack Helpers ---- */

bool dijun_cb1_unpack_p010(const uint16_t *p010_y,
                           const uint16_t *p010_uv,
                           uint32_t width,
                           uint32_t height,
                           uint16_t *out_y,
                           uint16_t *out_cb,
                           uint16_t *out_cr);

bool dijun_cb1_pack_p010(const uint16_t *y10,
                         const uint16_t *cb10,
                         const uint16_t *cr10,
                         uint32_t width,
                         uint32_t height,
                         uint16_t *p010_y,
                         uint16_t *p010_uv);

/* ---- Profile 5 IPT-PQ-C2 Zero-Lossy Round-Trip & CMv2.9/CMv4.0 Tone Mapping ---- */

bool dijun_cb1_profile5_ipt_roundtrip(const AVDOVIMetadata *metadata,
                                      size_t metadata_bytes,
                                      const double ipt_in[3],
                                      double ipt_out[3],
                                      double *max_abs_err);

bool dijun_cb1_cmv4_tonemap_rgb(const AVDOVIMetadata *metadata,
                                size_t metadata_bytes,
                                const dijun_hdr_tonemap_cfg_t *cfg,
                                const double pq_rgb_in[3],
                                double pq_rgb_out[3],
                                bool *cmv40_used);

/* ---- Immortalis-G925 MC16 ESSL 3.10 GLSL Shader Generator ---- */

size_t dijun_cb1_generate_essl310_fel_shader(const struct pl_cb1_dovi_reference *ref,
                                             bool embed_rgb8_tunnel,
                                             char *out_buf,
                                             size_t out_cap);

size_t dijun_cb1_generate_essl310_profile_shader(dijun_hdr_profile_t profile,
                                                 const struct pl_cb1_dovi_reference *ref,
                                                 double target_peak_nits,
                                                 bool embed_rgb8_tunnel,
                                                 char *out_buf,
                                                 size_t out_cap);

/* ---- Native Zero-FFmpeg NAL_UNSPEC62 RPU Bitstream Parser & Synthesizer ---- */

dijun_hdr_profile_t dijun_cb1_detect_profile(const AVDOVIMetadata *metadata,
                                              size_t metadata_bytes);

bool dijun_cb1_parse_rpu_nal62(const uint8_t *nal_buf,
                               size_t nal_len,
                               AVDOVIMetadata **out_metadata,
                               size_t *out_metadata_bytes,
                               dijun_hdr_profile_t *out_profile);

size_t dijun_cb1_synthesize_rpu_nal62(const AVDOVIMetadata *metadata,
                                      size_t metadata_bytes,
                                      uint8_t *out_nal,
                                      size_t out_cap);

/* ---- Profile 8.4 HLG (ARIB STD-B67 + System Gamma 1.2 OOTF -> PQ) & Unified Reconstructor ---- */

bool dijun_cb1_hlg_to_pq_rgb(const double hlg_rgb[3],
                             double nominal_peak_nits,
                             double pq_rgb_out[3]);

bool dijun_cb1_reconstruct_profile_frame(const AVDOVIMetadata *metadata,
                                         size_t metadata_bytes,
                                         dijun_hdr_profile_t profile_hint,
                                         const dijun_hdr_frame_420_t *bl,
                                         const dijun_hdr_frame_420_t *el,
                                         dijun_hdr_reconstructed_422_t *out);

/* ---- Dual-VC8000D BL + EL + RPU Timestamp Synchronizer ---- */

#define DIJUN_CB1_SYNC_RING_CAP 16u

typedef struct dijun_cb1_dual_sync dijun_cb1_dual_sync_t;

dijun_cb1_dual_sync_t *dijun_cb1_dual_sync_create(bool require_el, int64_t tolerance_us);
void dijun_cb1_dual_sync_destroy(dijun_cb1_dual_sync_t *sync);
void dijun_cb1_dual_sync_reset(dijun_cb1_dual_sync_t *sync);
bool dijun_cb1_dual_sync_push_bl(dijun_cb1_dual_sync_t *sync, int64_t pts_us, uintptr_t bl_token);
bool dijun_cb1_dual_sync_push_el(dijun_cb1_dual_sync_t *sync, int64_t pts_us, uintptr_t el_token);
bool dijun_cb1_dual_sync_push_rpu(dijun_cb1_dual_sync_t *sync, int64_t pts_us,
                                  const uint8_t *rpu_nal, size_t rpu_len);
bool dijun_cb1_dual_sync_pop_matched(dijun_cb1_dual_sync_t *sync,
                                     int64_t *out_pts_us,
                                     uintptr_t *out_bl_token,
                                     uintptr_t *out_el_token,
                                     AVDOVIMetadata **out_meta,
                                     size_t *out_meta_bytes,
                                     dijun_hdr_profile_t *out_profile);

/* ---- dijun XRING Dual Output Hardware Sinks ---- */

bool dijun_xring_sink_render_oled_peak_hdr(const AVDOVIMetadata *metadata,
                                           size_t metadata_bytes,
                                           const dijun_hdr_reconstructed_422_t *recon,
                                           const dijun_hdr_tonemap_cfg_t *cfg,
                                           dijun_oled_hdr_output_t *out);

bool dijun_xring_sink_render_dp_tunnel(struct dvbridge_context *ctx,
                                       const AVDOVIMetadata *metadata,
                                       size_t metadata_bytes,
                                       double pts,
                                       const dijun_hdr_reconstructed_422_t *recon,
                                       dijun_sink_mode_t mode,
                                       const dijun_hdr_tonemap_cfg_t *lldv_cfg,
                                       bool fel_reconstructed,
                                       dijun_dp_tunnel_output_t *out);

bool dijun_xring_sink_verify_rgb8_tunnel_packets(const uint32_t *rgb8_pixels,
                                                 uint32_t width,
                                                 uint32_t height,
                                                 uint32_t expected_packet_count,
                                                 const uint32_t *expected_packets,
                                                 uint32_t *verified_crc_ok_count);

#ifdef __cplusplus
}
#endif

#endif /* UNIOHOS_CB1_HDR_H */
