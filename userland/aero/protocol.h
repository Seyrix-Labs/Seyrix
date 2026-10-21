#ifndef SEYRIX_AERO_PROTOCOL_H
#define SEYRIX_AERO_PROTOCOL_H
#include <stdint.h>
#include <seyrix/ipc_abi.h>

#define AERO_PROTOCOL_VERSION 1u
#define AERO_APP_ONE 1u
#define AERO_APP_TWO 2u
#define AERO_APP_UI_DEMO 3u
#define AERO_MESSAGE_REGISTER 0xA901u
#define AERO_MESSAGE_REGISTERED 0xA902u
#define AERO_MESSAGE_CREATE 0xA903u
#define AERO_MESSAGE_CREATED 0xA904u
#define AERO_MESSAGE_PIXELS 0xA905u
#define AERO_MESSAGE_READY 0xA906u
#define AERO_MESSAGE_FOCUS 0xA907u
#define AERO_MESSAGE_KEY 0xA908u
#define AERO_MESSAGE_MOUSE 0xA909u
#define AERO_MESSAGE_CLOSE_REQUEST 0xA90Au
#define AERO_MESSAGE_CLOSED 0xA90Bu
#define AERO_MESSAGE_RESIZE 0xA90Cu
#define AERO_MESSAGE_RESIZE_ACK 0xA90Du
#define AERO_MESSAGE_APPEARANCE_QUERY 0xA90Eu
#define AERO_MESSAGE_APPEARANCE 0xA90Fu
#define AERO_MESSAGE_TITLE 0xA910u
#define AERO_MESSAGE_PIXEL_RUNS 0xA911u
#define AERO_MESSAGE_RESIZE_REJECT 0xA912u
/* A resize-capable client sends this after every pixel span for the new frame. */
#define AERO_MESSAGE_RESIZE_FRAME_READY 0xA913u

#define AERO_CAP_RESIZE 0x00000001u
#define AERO_CAP_APPEARANCE 0x00000002u
#define AERO_CAP_TITLE 0x00000004u
#define AERO_CAP_PIXEL_RUNS 0x00000008u
#define AERO_CAP_RESIZE_REJECT 0x00000010u
/* Pixel headers carry a generation so obsolete resize data cannot be promoted. */
#define AERO_CAP_RESIZE_FRAME 0x00000020u
#define AERO_CAPABILITIES_SUPPORTED (AERO_CAP_RESIZE|AERO_CAP_APPEARANCE|AERO_CAP_TITLE|AERO_CAP_PIXEL_RUNS|AERO_CAP_RESIZE_REJECT|AERO_CAP_RESIZE_FRAME)
#define AERO_CLIENT_WIDTH_MAX 640u
#define AERO_CLIENT_HEIGHT_MAX 360u
#define AERO_RESIZE_WIDTH_MIN 96u
#define AERO_RESIZE_HEIGHT_MIN 64u
#define AERO_PIXEL_HEADER_SIZE 16u
#define AERO_PIXEL_RUN_SIZE 8u
#define AERO_PIXEL_RUNS_MAX ((IPC_PAYLOAD-AERO_PIXEL_HEADER_SIZE)/AERO_PIXEL_RUN_SIZE)
#define AERO_TITLE_MAX 63u
#define AERO_PIXEL_CHUNK_MAX ((IPC_PAYLOAD-AERO_PIXEL_HEADER_SIZE)/sizeof(uint32_t))
#define AERO_KEY_ESCAPE 41u
#define AERO_KEY_TAB 43u
#define AERO_KEY_F9 66u
#define AERO_KEY_F12 69u

struct aero_register { uint16_t version, app_id; uint32_t capabilities; };
struct aero_registered { uint16_t version, reserved; uint32_t app_id; };
struct aero_create { uint16_t version, width, height, reserved; };
struct aero_created { uint16_t version, reserved; uint32_t window_id; };
/* The generation halves occupy fields older clients leave zero. */
struct aero_pixel_update { uint16_t version, generation_low; uint32_t window_id, offset; uint16_t count, generation_high; };
/* RLE updates contain count nonempty color runs beginning at offset. The
 * decoded pixels are contiguous in the same row and may not cross its edge. */
struct aero_pixel_run_update { uint16_t version, generation_low; uint32_t window_id, offset; uint16_t count, generation_high; };
struct aero_pixel_run { uint16_t length, reserved; uint32_t color; };
struct aero_resize { uint16_t version, width, height, reserved; uint32_t window_id, serial; };
struct aero_ready { uint16_t version, reserved; uint32_t window_id; };
struct aero_focus { uint16_t version, focused; uint32_t window_id; };
struct aero_key { uint16_t version, pressed; uint32_t window_id, usage; };
struct aero_mouse { uint16_t version, type; uint32_t window_id; int16_t x, y; uint32_t buttons, code, value; };
struct aero_close { uint16_t version, reserved; uint32_t window_id; };
struct aero_appearance_query { uint16_t version,reserved; };
struct aero_appearance_update {
    uint16_t version;
    uint8_t mode,reserved;
    uint32_t desktop,menu,window,secondary,text,muted,accent,border;
};
struct aero_title { uint16_t version, length; uint32_t window_id; char text[AERO_TITLE_MAX+1u]; };

#ifdef __cplusplus
#define AERO_STATIC_ASSERT static_assert
#else
#define AERO_STATIC_ASSERT _Static_assert
#endif
AERO_STATIC_ASSERT(sizeof(struct aero_register)==8, "Aero registration ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_registered)==8, "Aero registration response ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_create)==8, "Aero create ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_created)==8, "Aero create response ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_pixel_update)==AERO_PIXEL_HEADER_SIZE, "Aero pixel update ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_pixel_run_update)==AERO_PIXEL_HEADER_SIZE, "Aero RLE update ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_pixel_run)==AERO_PIXEL_RUN_SIZE, "Aero pixel run ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_resize)==16, "Aero resize ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_ready)==8, "Aero ready ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_focus)==8, "Aero focus ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_key)==12, "Aero keyboard ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_mouse)==24, "Aero mouse ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_close)==8, "Aero close ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_appearance_query)==4, "Aero appearance query ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_appearance_update)==36, "Aero appearance update ABI");
AERO_STATIC_ASSERT(sizeof(struct aero_title)==72, "Aero window title ABI");
#undef AERO_STATIC_ASSERT

#endif
