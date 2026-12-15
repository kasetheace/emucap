#ifndef EMUCAP_TRACE_H
#define EMUCAP_TRACE_H

#include <stdint.h>

/* Optional Android-only instrumentation. No ROM image is copied into a trace. */
#if defined(SE_PLATFORM_ANDROID)
void emucap_trace_cpu_scope(uint8_t active);
void emucap_trace_writer_context(uint32_t pc,uint32_t opcode,uint8_t thumb);
void emucap_trace_on_write(uint32_t address,uint32_t before,uint32_t after,uint8_t width);
void emucap_trace_audio_write(uint32_t address,uint32_t value,uint8_t width);
void emucap_trace_on_keys(uint16_t active_low_keyinput);
void emucap_trace_on_instruction(uint32_t address, uint32_t opcode, uint8_t thumb, const uint32_t *regs, const uint8_t *ewram, const uint8_t *iwram);
void emucap_trace_bg_frame(const uint8_t *vram,const uint8_t *palette,uint16_t dispcnt,const uint16_t *control,const uint16_t *scroll);
void emucap_trace_research_frame(const uint8_t *rgba,const uint8_t *iwram,uint32_t step,uint32_t elapsed,uint16_t mask,uint16_t duration);
void emucap_trace_on_frame(const uint8_t *rom, uint32_t rom_size,
                           const uint8_t *ewram, const uint8_t *iwram, const uint8_t *obj_vram, const uint8_t *oam, const uint8_t *obj_palette, uint16_t dispcnt);
#endif

#endif /* EMUCAP_TRACE_H */
