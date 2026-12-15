/*
 * EmuCap - bounded, opt-in GBA action tracing for Android.
 *
 * Hot path: one instruction hit counter / sampled ordered PC per instruction.
 * Frame-boundary batches use buffered disk I/O; instruction hooks do not.
 * Outputs instruction coverage and frame-level RAM differences, NOT an
 * exhaustive bus-write trace or a reconstruction of the game's C source.
 */
#include "emucap_trace.h"
#include <jni.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#include <sched.h>
#include <stdlib.h>
#include <unistd.h>

#define TRACE_PC_CAP 65536u
#define TRACE_SAMPLE_CAP 262144u
#define TRACE_CHANGE_CAP 8192u
#define TRACE_BUTTON_CAP 1024u
#define TRACE_FRAME_CAP 0u /* no automatic frame stop */
#define TRACE_ANIM_CAP 16384u
#define TRACE_SAMPLE_PER_PRESS 4096u
#define TRACE_VRAM_CAP 2u
#define TRACE_OAM_CAP 2u
typedef struct { uint32_t frame; uint8_t bytes[32768]; } TraceVram;
typedef struct { uint32_t frame, vram_index; uint16_t dispcnt; uint8_t oam[1024], palette[512]; } TraceOam;
static TraceVram vram_snap[TRACE_VRAM_CAP];
static TraceOam oam_snap[TRACE_OAM_CAP];
static uint32_t vram_count, oam_count, vram_overflow, oam_overflow;
static uint8_t last_vram[32768];
static bool have_vram;
static uint32_t active_vram_index;
static void write_hex(FILE *fp, const uint8_t *p, size_t n) {
    static const char digits[]="0123456789abcdef";
    char buf[4096];
    while(n) {size_t k=n>2048?2048:n; for(size_t i=0;i<k;i++){buf[2*i]=digits[p[i]>>4];buf[2*i+1]=digits[p[i]&15];} fwrite(buf,2,k,fp);p+=k;n-=k;}
}

typedef struct {
    uint32_t pc;
    uint32_t opcode;
    uint32_t hits;
    uint32_t first_frame;
    uint8_t thumb;
    uint8_t used;
} TracePc;

typedef struct {
    uint32_t pc;
    uint32_t opcode;
    uint32_t frame;
    uint32_t button_event;
    uint8_t thumb;
} TraceSample;

typedef struct {
    uint32_t frame;
    uint32_t address;
    uint8_t before, after;
} TraceChange;

typedef struct {
    uint32_t frame;
    uint16_t keyinput;
} TraceButtons;

typedef struct { uint32_t frame, pc, lr, r[4], cursor; uint16_t keys, countdown; uint8_t clip, rate; } TraceAnim;
static TraceAnim anim[TRACE_ANIM_CAP];
static uint32_t anim_count, anim_overflow;
/* Actor_UpdateSprite receives the gameplay actor in R0 according to the
 * recovered Actor_Update call path. This is not the animation VM record.
 * Restrict this game-specific hook to the expected cartridge header. */
#define TRACE_ACTOR_SIZE 238u
#define TRACE_ACTOR_CAP 4096u
typedef struct { uint32_t frame, base, caller; uint8_t bytes[TRACE_ACTOR_SIZE]; } TraceActor;
static TraceActor actor_snap[TRACE_ACTOR_CAP];
static uint32_t actor_count, actor_overflow;
static bool aa_header_candidate;
#define TRACE_WRITE_CAP 262144u
typedef struct { uint32_t frame, pc, opcode, address, before, after; uint8_t width, thumb; } TraceWrite;
static TraceWrite writes[TRACE_WRITE_CAP];
static uint32_t write_count;
static uint64_t write_overflow;
static uint32_t writer_pc, writer_opcode;
static uint8_t writer_thumb;
static bool writer_valid;
static atomic_bool recording = ATOMIC_VAR_INIT(false);
static atomic_uint in_callback = ATOMIC_VAR_INIT(0);
static TracePc pc_hits[TRACE_PC_CAP];
static TraceSample samples[TRACE_SAMPLE_CAP];
static TraceChange changes[TRACE_CHANGE_CAP];
static TraceButtons buttons[TRACE_BUTTON_CAP];
static uint8_t previous_ewram[256 * 1024];
static uint8_t previous_iwram[32 * 1024];
static bool have_ram_baseline;
static uint16_t last_keys;
static uint32_t current_button_event;
static uint32_t remaining_sample;
static uint32_t frame_count, pc_count, sample_count, change_count, button_count;
static uint64_t instructions_seen;
static uint64_t rom_fingerprint;
static uint32_t rom_bytes;
static bool rom_hashed;
static uint32_t pc_overflow, change_overflow, button_overflow;
static uint64_t sample_overflow;
typedef struct { FILE *fp; uint64_t total; } TraceSpool;
static bool spool_error;
static TraceSpool spool_buttons;
static TraceSpool spool_samples;
static TraceSpool spool_changes;
static TraceSpool spool_anim;
static TraceSpool spool_actor_snap;
static TraceSpool spool_writes;
static TraceSpool spool_vram_snap;
static TraceSpool spool_oam_snap;
static TraceSpool spool_research;
static TraceSpool spool_bg_bank,spool_bg_frame,spool_audio,spool_combat;
#define COMBAT_CAP 4096u
typedef struct {uint32_t frame,pc,opcode,lr,r[4],rng;uint8_t target[0xb2],other[0x60];uint8_t other_valid;} TraceCombat;
static TraceCombat combat_rows[COMBAT_CAP];
static uint32_t combat_count;
static uint64_t combat_overflow;
typedef struct {uint32_t frame,pc,address,value;uint8_t width,thumb;} TraceAudio;
#define AUDIO_CAP 8192u
static TraceAudio audio_rows[AUDIO_CAP];
static uint32_t audio_count;
static uint64_t audio_overflow;
typedef struct {uint32_t frame,index;uint8_t vram[65536],palette[512];} TraceBgBank;
typedef struct {uint32_t frame,index;uint16_t dispcnt,control[4],scroll[8];} TraceBgFrame;
static TraceBgBank bg_last;
static bool bg_have=false;

typedef struct {uint32_t frame,step,elapsed;uint16_t watch[5],mask,duration;uint8_t rgb565[240*160*2];} TraceResearch;
static void close_spools(void) {
    if(spool_combat.fp)fclose(spool_combat.fp);
    spool_combat=(TraceSpool){0};combat_count=0;combat_overflow=0;
    if(spool_audio.fp)fclose(spool_audio.fp);
    spool_audio=(TraceSpool){0};audio_count=0;audio_overflow=0;
    if(spool_bg_bank.fp)fclose(spool_bg_bank.fp);
    if(spool_bg_frame.fp)fclose(spool_bg_frame.fp);
    spool_bg_bank=(TraceSpool){0};spool_bg_frame=(TraceSpool){0};bg_have=false;
    if(spool_research.fp)fclose(spool_research.fp);
    spool_research=(TraceSpool){0};
    if(spool_buttons.fp) fclose(spool_buttons.fp); spool_buttons=(TraceSpool){0};
    if(spool_samples.fp) fclose(spool_samples.fp); spool_samples=(TraceSpool){0};
    if(spool_changes.fp) fclose(spool_changes.fp); spool_changes=(TraceSpool){0};
    if(spool_anim.fp) fclose(spool_anim.fp); spool_anim=(TraceSpool){0};
    if(spool_actor_snap.fp) fclose(spool_actor_snap.fp); spool_actor_snap=(TraceSpool){0};
    if(spool_writes.fp) fclose(spool_writes.fp); spool_writes=(TraceSpool){0};
    if(spool_vram_snap.fp) fclose(spool_vram_snap.fp); spool_vram_snap=(TraceSpool){0};
    if(spool_oam_snap.fp) fclose(spool_oam_snap.fp); spool_oam_snap=(TraceSpool){0};
}
static bool open_spool(TraceSpool *s,const char *dir,const char *tag) {
    size_t n=strlen(dir)+strlen(tag)+32;
    char *path=malloc(n); if(!path)return false;
    snprintf(path,n,"%s/emucap-%s-XXXXXX",dir,tag);
    int fd=mkstemp(path);
    if(fd>=0) {
        unlink(path); /* private anonymous file, removed automatically on close */
        s->fp=fdopen(fd,"w+b");
        if(!s->fp)close(fd);
        else setvbuf(s->fp,NULL,_IOFBF,256u*1024u);
    }
    free(path);
    return s->fp!=NULL;
}
static bool open_spools(const char *dir) {
    close_spools();
    if(!(open_spool(&spool_buttons,dir,"buttons") && open_spool(&spool_samples,dir,"samples") && open_spool(&spool_changes,dir,"changes") && open_spool(&spool_anim,dir,"anim") && open_spool(&spool_actor_snap,dir,"actor_snap") && open_spool(&spool_writes,dir,"writes") && open_spool(&spool_vram_snap,dir,"vram_snap") && open_spool(&spool_oam_snap,dir,"oam_snap") && open_spool(&spool_research,dir,"research") && open_spool(&spool_bg_bank,dir,"bg_bank") && open_spool(&spool_bg_frame,dir,"bg_frame") && open_spool(&spool_audio,dir,"audio") && open_spool(&spool_combat,dir,"combat"))) {
        close_spools();return false;
    }
    spool_error=false;return true;
}
static void flush_spool(TraceSpool *s,void *data,size_t size,uint32_t *count) {
    if(!*count || spool_error)return;
    size_t written=fwrite(data,size,*count,s->fp);
    s->total+=written;
    if(written!=*count || ferror(s->fp)) {spool_error=true;return;}
    *count=0;
}
static void flush_spools(void) {
    flush_spool(&spool_combat,combat_rows,sizeof(combat_rows[0]),&combat_count);
    flush_spool(&spool_audio,audio_rows,sizeof(audio_rows[0]),&audio_count);
    flush_spool(&spool_buttons,buttons,sizeof(buttons[0]),&button_count);
    flush_spool(&spool_samples,samples,sizeof(samples[0]),&sample_count);
    flush_spool(&spool_changes,changes,sizeof(changes[0]),&change_count);
    flush_spool(&spool_anim,anim,sizeof(anim[0]),&anim_count);
    flush_spool(&spool_actor_snap,actor_snap,sizeof(actor_snap[0]),&actor_count);
    flush_spool(&spool_writes,writes,sizeof(writes[0]),&write_count);
    flush_spool(&spool_vram_snap,vram_snap,sizeof(vram_snap[0]),&vram_count);
    flush_spool(&spool_oam_snap,oam_snap,sizeof(oam_snap[0]),&oam_count);
}
static bool prepare_spools(void) {
    flush_spools();
    if(spool_error)return false;
    if(fflush(spool_buttons.fp)!=0 || fseek(spool_buttons.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_samples.fp)!=0 || fseek(spool_samples.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_changes.fp)!=0 || fseek(spool_changes.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_anim.fp)!=0 || fseek(spool_anim.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_actor_snap.fp)!=0 || fseek(spool_actor_snap.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_writes.fp)!=0 || fseek(spool_writes.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_vram_snap.fp)!=0 || fseek(spool_vram_snap.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_oam_snap.fp)!=0 || fseek(spool_oam_snap.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_research.fp)!=0 || fseek(spool_research.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_bg_bank.fp)!=0 || fseek(spool_bg_bank.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_bg_frame.fp)!=0 || fseek(spool_bg_frame.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_audio.fp)!=0 || fseek(spool_audio.fp,0,SEEK_SET)!=0)return false;
    if(fflush(spool_combat.fp)!=0 || fseek(spool_combat.fp,0,SEEK_SET)!=0)return false;
    return true;
}

/* A stop on the UI thread must not access the buffers during an emulator write. */
static bool trace_enter(void) {
    if (!atomic_load_explicit(&recording, memory_order_acquire)) return false;
    atomic_fetch_add_explicit(&in_callback, 1u, memory_order_acq_rel);
    if (!atomic_load_explicit(&recording, memory_order_acquire)) {
        atomic_fetch_sub_explicit(&in_callback, 1u, memory_order_acq_rel);
        return false;
    }
    return true;
}
static void trace_leave(void) {
    atomic_fetch_sub_explicit(&in_callback, 1u, memory_order_release);
}
static void trace_quiesce(void) {
    atomic_store_explicit(&recording, false, memory_order_release);
    while (atomic_load_explicit(&in_callback, memory_order_acquire) != 0u) {
        sched_yield();
    }
}

/* Context survives multi-phase CPU operations but is only active inside CPU execution. */
static bool cpu_scope;
void emucap_trace_cpu_scope(uint8_t active) { cpu_scope=active!=0; }
void emucap_trace_writer_context(uint32_t pc,uint32_t opcode,uint8_t thumb) {
    writer_pc=pc; writer_opcode=opcode; writer_thumb=thumb; writer_valid=true;
}
void emucap_trace_on_write(uint32_t address,uint32_t before,uint32_t after,uint8_t width) {
    if(!cpu_scope || !writer_valid || !trace_enter()) return;
    if(before!=after) {
        if(write_count<TRACE_WRITE_CAP) {
            TraceWrite *w=&writes[write_count++];
            w->frame=frame_count; w->pc=writer_pc; w->opcode=writer_opcode;
            w->address=address; w->before=before; w->after=after; w->width=width; w->thumb=writer_thumb;
        } else write_overflow++;
    }
    trace_leave();
}
void emucap_trace_audio_write(uint32_t address,uint32_t value,uint8_t width){
    if(address<0x04000060u||address>=0x04000090u||!cpu_scope||!writer_valid||!trace_enter())return;
    /* Preserve repeated writes: hardware trigger bits can retrigger a sound. */
    if(audio_count<AUDIO_CAP){
      TraceAudio *a=&audio_rows[audio_count++];a->frame=frame_count;a->pc=writer_pc;a->address=address;a->value=value;a->width=width;a->thumb=writer_thumb;
    }else audio_overflow++;
    trace_leave();
}
void emucap_trace_on_keys(uint16_t active_low_keyinput) {
    if (!trace_enter()) return;
    active_low_keyinput &= 0x03ffu;
    if (active_low_keyinput != last_keys) {
        last_keys = active_low_keyinput;
        if (button_count < TRACE_BUTTON_CAP) {
            buttons[button_count].frame = frame_count;
            buttons[button_count].keyinput = active_low_keyinput;
            current_button_event = (uint32_t)(spool_buttons.total + button_count + 1);
            button_count++;
        } else {
            button_overflow++;
            current_button_event = 0;
        }
        remaining_sample = TRACE_SAMPLE_PER_PRESS;
    }
    trace_leave();
}

static void capture_actor(uint32_t base, uint32_t caller, const uint8_t *ewram, const uint8_t *iwram) {
    if(base & 3u) return;
    const uint8_t *p=NULL;
    if(base>=0x02000000u && base<=0x02040000u-TRACE_ACTOR_SIZE) p=ewram+(base-0x02000000u);
    else if(base>=0x03000000u && base<=0x03008000u-TRACE_ACTOR_SIZE) p=iwram+(base-0x03000000u);
    if(!p) return;
    /* Require a plausible state routine in cartridge code. Avoid treating
       arbitrary R0 memory as an actor if a hook interpretation is wrong. */
    uint32_t update=(uint32_t)p[0x10]|((uint32_t)p[0x11]<<8)|((uint32_t)p[0x12]<<16)|((uint32_t)p[0x13]<<24);
    if(update<0x08000000u || update>=0x09000000u) return;
    if(actor_count>=TRACE_ACTOR_CAP) { actor_overflow++; return; }
    TraceActor *s=&actor_snap[actor_count++];
    s->frame=frame_count; s->base=base; s->caller=caller;
    memcpy(s->bytes,p,TRACE_ACTOR_SIZE);
}
static const uint8_t *combat_ram(uint32_t p,uint32_t size,const uint8_t *e,const uint8_t *i){
    if(p>=0x02000000u&&p<=0x02040000u-size)return e+p-0x02000000u;
    if(p>=0x03000000u&&p<=0x03008000u-size)return i+p-0x03000000u;
    return NULL;
}
static void capture_combat(uint32_t pc,uint32_t opcode,const uint32_t *regs,const uint8_t *e,const uint8_t *i){
    const uint8_t *target=combat_ram(regs[0],0xb2,e,i);
    if(!target||(regs[0]&3u))return;
    bool terrain=pc==0x08003314u||pc==0x08003498u;
    if(terrain && (regs[1]!=regs[0]+0x74u||!target[0x80]))return;
    if(combat_count>=COMBAT_CAP){combat_overflow++;return;}
    TraceCombat *r=&combat_rows[combat_count++];memset(r,0,sizeof(*r));
    r->frame=frame_count;r->pc=pc;r->opcode=opcode;r->lr=regs[14];memcpy(r->r,regs,sizeof(r->r));
    memcpy(r->target,target,sizeof(r->target));memcpy(&r->rng,i+0x6c50,4);
    if(pc!=0x0800e050u){
        const uint8_t *other=combat_ram(regs[1],sizeof(r->other),e,i);
        if(other){memcpy(r->other,other,sizeof(r->other));r->other_valid=1;}
    }
}
void emucap_trace_on_instruction(uint32_t address, uint32_t opcode, uint8_t thumb, const uint32_t *regs, const uint8_t *ewram, const uint8_t *iwram) {
    if (!trace_enter()) return;
    instructions_seen++;
    if(aa_header_candidate && thumb && (address==0x08003314u||address==0x08003498u||address==0x080243f8u||address==0x0805c0acu||address==0x0800e050u))capture_combat(address,opcode,regs,ewram,iwram);
    if(aa_header_candidate && thumb && address==0x080050b4u)
        capture_actor(regs[0],regs[14],ewram,iwram);
    if (address==0x0810e9c0u || address==0x080f0434u || address==0x0810ebc8u || address==0x08115a98u || address==0x08115a9cu) {
        if(anim_count<TRACE_ANIM_CAP) {
            TraceAnim *a=&anim[anim_count++]; memset(a,0,sizeof(*a));
            a->frame=frame_count; a->pc=address; a->lr=regs[14]; a->keys=last_keys;
            memcpy(a->r,regs,sizeof(a->r));
            uint32_t p=regs[0]; const uint8_t *m=NULL;
            if(p>=0x02000000u && p<=0x02040000u-32u) m=ewram+(p-0x02000000u);
            if(p>=0x03000000u && p<=0x03008000u-32u) m=iwram+(p-0x03000000u);
            if(m && address==0x0810e9c0u) {
                a->cursor=(uint32_t)m[14]|((uint32_t)m[15]<<8)|((uint32_t)m[16]<<16)|((uint32_t)m[17]<<24);
                a->countdown=m[22]|((uint16_t)m[23]<<8); a->clip=m[26]; a->rate=m[28];
            }
        } else anim_overflow++;
    }

    if (remaining_sample) {
        if (sample_count < TRACE_SAMPLE_CAP) {
            TraceSample *sample = &samples[sample_count++];
            sample->pc = address;
            sample->opcode = opcode;
            sample->frame = frame_count;
            sample->button_event = current_button_event;
            sample->thumb = thumb;
        } else sample_overflow++;
        remaining_sample--;
    }

    /* The ROM appears in three mirrored 32 MiB GBA bus regions.
       Normalize those mirrors so one function maps to one ROM address. */
    if (address >= 0x08000000u && address < 0x0e000000u) {
        uint32_t pc = 0x08000000u | ((address - 0x08000000u) & 0x01fffffeu);
        uint32_t slot = ((pc >> 1) * 2654435761u) & (TRACE_PC_CAP - 1u);
        bool found = false;
        for (unsigned n = 0; n < 32; ++n) {
            TracePc *entry = &pc_hits[(slot + n) & (TRACE_PC_CAP - 1u)];
            if (!entry->used) {
                entry->used = 1;
                entry->pc = pc;
                entry->opcode = opcode;
                entry->thumb = thumb;
                entry->hits = 1;
                entry->first_frame = frame_count;
                pc_count++;
                found = true;
                break;
            }
            if (entry->pc == pc && entry->thumb == thumb) {
                if (entry->hits != UINT32_MAX) entry->hits++;
                found = true;
                break;
            }
        }
        if (!found) pc_overflow++;
    }
    trace_leave();
}

static void trace_diff_ram(const uint8_t *curr, uint8_t *prev,
                           uint32_t size, uint32_t base) {
    unsigned captured_this_frame = 0;
    for (uint32_t i = 0; i < size; ++i) {
        if ((i&63u)==0 && size-i>=64u && memcmp(curr+i,prev+i,64)==0) {i+=63;continue;}
        if (curr[i] != prev[i]) {
            if (captured_this_frame < 32u && change_count < TRACE_CHANGE_CAP) {
                TraceChange *change = &changes[change_count++];
                change->frame = frame_count;
                change->address = base + i;
                change->before = prev[i];
                change->after = curr[i];
                captured_this_frame++;
            } else {
                change_overflow++;
            }
            prev[i] = curr[i];
        }
    }
}

void emucap_trace_on_frame(const uint8_t *rom, uint32_t rom_size,
                           const uint8_t *ewram, const uint8_t *iwram, const uint8_t *obj_vram, const uint8_t *oam, const uint8_t *obj_palette, uint16_t dispcnt) {
    if (!trace_enter()) return;
    aa_header_candidate=rom && rom_size==0x01000000u &&
        memcmp(rom+0xacu,"BDVE",4)==0 && rom[0xbcu]==0;
    /* ROM identification is computed once per trace and never copies ROM data.
       FNV-1a is a comparison fingerprint, not a security digest. */
    if (!rom_hashed && rom && rom_size > 0 && rom_size <= 32u * 1024u * 1024u) {
        uint64_t hash = UINT64_C(14695981039346656037);
        for (uint32_t i = 0; i < rom_size; ++i) {
            hash ^= rom[i];
            hash *= UINT64_C(1099511628211);
        }
        rom_fingerprint = hash;
        rom_bytes = rom_size;
        rom_hashed = true;
    }
    if (!have_ram_baseline) {
        memcpy(previous_ewram, ewram, sizeof(previous_ewram));
        memcpy(previous_iwram, iwram, sizeof(previous_iwram));
        have_ram_baseline = true;
    } else {
        trace_diff_ram(ewram, previous_ewram, sizeof(previous_ewram), 0x02000000u);
        trace_diff_ram(iwram, previous_iwram, sizeof(previous_iwram), 0x03000000u);
    }
    /* Capture only changed tile banks; frame OAM links to the exact bank version.
       UINT32_MAX signals an unavailable bank after overflow. */
    if(!have_vram || memcmp(last_vram,obj_vram,32768)!=0) {
        memcpy(last_vram,obj_vram,32768); have_vram=true;
        active_vram_index=UINT32_MAX;
        if(vram_count<TRACE_VRAM_CAP) {
            active_vram_index=(uint32_t)(spool_vram_snap.total+vram_count);
            vram_snap[vram_count].frame=frame_count;
            memcpy(vram_snap[vram_count++].bytes,obj_vram,32768);
        } else vram_overflow++;
    }
    if(oam_count<TRACE_OAM_CAP) {
        TraceOam *s=&oam_snap[oam_count++];
        s->frame=frame_count; s->vram_index=active_vram_index; s->dispcnt=dispcnt;
        memcpy(s->oam,oam,1024); memcpy(s->palette,obj_palette,512);
    } else oam_overflow++;
    /* Batch writes once per frame; no disk I/O in instruction/write callbacks.
       Storage stalls can slow emulation. Stop recording on an I/O error. */
    flush_spools();
    if(spool_error) atomic_store_explicit(&recording,false,memory_order_release);
    frame_count++;
    
    trace_leave();
}

void emucap_trace_bg_frame(const uint8_t *vram,const uint8_t *palette,uint16_t dispcnt,const uint16_t *control,const uint16_t *scroll){
    if(!trace_enter())return;
    /* Called immediately before on_frame, so IDs align with its OBJ snapshots. */
    if(!bg_have||memcmp(bg_last.vram,vram,65536)||memcmp(bg_last.palette,palette,512)){
      bg_last.frame=frame_count;bg_last.index=(uint32_t)spool_bg_bank.total;
      memcpy(bg_last.vram,vram,65536);memcpy(bg_last.palette,palette,512);
      if(fwrite(&bg_last,sizeof(bg_last),1,spool_bg_bank.fp)!=1)spool_error=true;
      else {spool_bg_bank.total++;bg_have=true;}
    }
    if(!spool_error){
      TraceBgFrame row={0};row.frame=frame_count;row.index=bg_last.index;row.dispcnt=dispcnt;
      memcpy(row.control,control,sizeof(row.control));memcpy(row.scroll,scroll,sizeof(row.scroll));
      if(fwrite(&row,sizeof(row),1,spool_bg_frame.fp)!=1)spool_error=true;else spool_bg_frame.total++;
    }
    if(spool_error)atomic_store_explicit(&recording,false,memory_order_release);
    trace_leave();
}
void emucap_trace_research_frame(const uint8_t *rgba,const uint8_t *iwram,uint32_t step,uint32_t elapsed,uint16_t mask,uint16_t duration){
    if(!trace_enter())return;
    TraceResearch row={0};
    row.frame=frame_count?frame_count-1:0;row.step=step;row.elapsed=elapsed;row.mask=mask;row.duration=duration;
    const uint16_t offsets[]={0x3100,0x3f14,0x3f6c,0x3b5c,0x3128};
    for(int i=0;i<5;i++)row.watch[i]=iwram[offsets[i]]|(iwram[offsets[i]+1]<<8);
    for(unsigned i=0;i<240u*160u;i++){
      uint16_t p=((rgba[i*4]>>3)<<11)|((rgba[i*4+1]>>2)<<5)|(rgba[i*4+2]>>3);
      row.rgb565[i*2]=p&255;row.rgb565[i*2+1]=p>>8;
    }
    if(fwrite(&row,sizeof(row),1,spool_research.fp)!=1){spool_error=true;atomic_store_explicit(&recording,false,memory_order_release);}
    else spool_research.total++;
    trace_leave();
}

JNIEXPORT jboolean JNICALL
Java_com_sky_SkyEmu_EnhancedNativeActivity_emucapStartTrace(JNIEnv *env, jobject obj, jstring directory) {
    (void)obj;
    if (atomic_load_explicit(&recording, memory_order_acquire)) return JNI_FALSE;
    trace_quiesce();
    if(!directory)return JNI_FALSE;
    const char *dir=(*env)->GetStringUTFChars(env,directory,NULL);
    if(!dir)return JNI_FALSE;
    bool opened=open_spools(dir);
    (*env)->ReleaseStringUTFChars(env,directory,dir);
    if(!opened)return JNI_FALSE;
    memset(pc_hits, 0, sizeof(pc_hits));
    frame_count = pc_count = sample_count = change_count = button_count = 0;
    pc_overflow = change_overflow = button_overflow = 0;
    instructions_seen = 0; anim_count = anim_overflow = 0;
    rom_fingerprint = 0;
    rom_bytes = 0;
    rom_hashed = false;
    current_button_event = 0;
    remaining_sample = 0;
    last_keys = 0x03ffu;
    have_ram_baseline = false;
    write_count=0; write_overflow=0; sample_overflow=0;
    actor_count=actor_overflow=0; aa_header_candidate=false;
    have_vram=false; active_vram_index=UINT32_MAX;
    vram_count=oam_count=vram_overflow=oam_overflow=0;
    atomic_store_explicit(&recording, true, memory_order_release);
    return JNI_TRUE;
}

/* JSON is generated off the emulator thread, after writes have stopped. */
JNIEXPORT jboolean JNICALL
Java_com_sky_SkyEmu_EnhancedNativeActivity_emucapStopTrace(JNIEnv *env, jobject obj, jstring filename) {
    (void)obj;
    trace_quiesce();
    if (!filename || !prepare_spools()) { close_spools(); return JNI_FALSE; }
    const char *path = (*env)->GetStringUTFChars(env, filename, NULL);
    if (!path) { close_spools(); return JNI_FALSE; }
    FILE *fp = fopen(path, "wb");
    (*env)->ReleaseStringUTFChars(env, filename, path);
    if (!fp) { close_spools(); return JNI_FALSE; }

    fprintf(fp, "{\n  \"schema\": \"emucap.gba.trace.v1\",\n");
    fprintf(fp, "  \"rom_included\": false,\n  \"frame_limit\": %u,\n", TRACE_FRAME_CAP);
    fprintf(fp, "  \"rom_fingerprint_fnv1a64\": \"0x%016llx\",\n  \"rom_bytes\": %u,\n",
            (unsigned long long)rom_fingerprint, rom_bytes);
    fprintf(fp, "  \"frames\": %u,\n  \"instructions_observed\": %llu,\n",
            frame_count, (unsigned long long)instructions_seen);
    fprintf(fp, "  \"pc_overflow\": %u,\n  \"ram_change_overflow\": %u,\n  \"button_overflow\": %u,\n",
            pc_overflow, change_overflow, button_overflow);
    fprintf(fp,"  \"actor_capture_note\":\"Candidate BDVE v0 header; snapshots at Actor_UpdateSprite entry after movement/collision. Player role inferred only from prior story-mode address; exact revision and hook require validation.\",\n");
    fprintf(fp,"  \"sample_overflow\":%llu,\n",(unsigned long long)sample_overflow);
    fprintf(fp, "  \"keyinput_note\": \"GBA key register, active low; 0 means pressed\",\n");
    fprintf(fp, "  \"ram_note\": \"Changes are frame-to-frame samples, max 32 bytes per RAM region per frame\",\n");
    fprintf(fp, "  \"pc_note\": \"Canonical ROM bus addresses; executed code outside ROM omitted from pc_coverage\",\n");

    fprintf(fp, "  \"button_changes\": [\n");
    for (uint64_t i=0;i<spool_buttons.total;i++) {
        TraceButtons row;
        if(fread(&row,sizeof(row),1,spool_buttons.fp)!=1){spool_error=true;break;}

        fprintf(fp, "    {\"event\":%u,\"frame\":%u,\"keyinput\":\"0x%03x\"}%s\n",
                (unsigned)(i + 1), row.frame, row.keyinput,
                i + 1 < spool_buttons.total ? "," : "");
    }
    fprintf(fp, "  ],\n  \"animation_overflow\": %u,\n  \"animation_events\": [\n",anim_overflow);
    for (uint64_t i=0;i<spool_anim.total;i++) {
        TraceAnim row;
        if(fread(&row,sizeof(row),1,spool_anim.fp)!=1){spool_error=true;break;}

        TraceAnim *a=&row;
        fprintf(fp,"    {\"frame\":%u,\"pc\":\"0x%08x\",\"lr\":\"0x%08x\",\"actor\":\"0x%08x\",\"r1\":\"0x%08x\",\"r2\":\"0x%08x\",\"r3\":\"0x%08x\",\"cursor\":\"0x%08x\",\"clip\":%u,\"rate\":%u,\"countdown\":%u,\"keyinput\":%u}%s\n",a->frame,a->pc,a->lr,a->r[0],a->r[1],a->r[2],a->r[3],a->cursor,a->clip,a->rate,a->countdown,a->keys,i+1<spool_anim.total?",":"");
    
    }
    fprintf(fp, "  ],\n  \"instruction_samples\": [\n");
    for (uint64_t i=0;i<spool_samples.total;i++) {
        TraceSample row;
        if(fread(&row,sizeof(row),1,spool_samples.fp)!=1){spool_error=true;break;}

        fprintf(fp, "    {\"frame\":%u,\"button_event\":%u,\"pc\":\"0x%08x\",\"opcode\":\"0x%08x\",\"thumb\":%s}%s\n",
                row.frame, row.button_event, row.pc,
                row.opcode, row.thumb ? "true" : "false",
                i + 1 < spool_samples.total ? "," : "");
    }
    fprintf(fp, "  ],\n  \"pc_coverage\": [\n");
    uint32_t written = 0;
    for (uint32_t i = 0; i < TRACE_PC_CAP; ++i) {
        TracePc *p = &pc_hits[i];
        if (!p->used) continue;
        fprintf(fp, "    {\"pc\":\"0x%08x\",\"opcode\":\"0x%08x\",\"thumb\":%s,\"hits\":%u,\"first_frame\":%u}%s\n",
                p->pc, p->opcode, p->thumb ? "true" : "false",
                p->hits, p->first_frame, ++written < pc_count ? "," : "");
    }
    fprintf(fp, "  ],\n  \"ram_changes\": [\n");
    for (uint64_t i=0;i<spool_changes.total;i++) {
        TraceChange row;
        if(fread(&row,sizeof(row),1,spool_changes.fp)!=1){spool_error=true;break;}

        fprintf(fp, "    {\"frame\":%u,\"address\":\"0x%08x\",\"before\":%u,\"after\":%u}%s\n",
                row.frame, row.address,
                row.before, row.after,
                i + 1 < spool_changes.total ? "," : "");
    }
    fprintf(fp,"  ],\n  \"actor_overflow\":%u,\n  \"actor_snapshots\":[\n",actor_overflow);
    for (uint64_t i=0;i<spool_actor_snap.total;i++) {
        TraceActor row;
        if(fread(&row,sizeof(row),1,spool_actor_snap.fp)!=1){spool_error=true;break;}

        TraceActor *s=&row;
        fprintf(fp,"    {\"frame\":%u,\"base\":\"0x%08x\",\"caller_return\":\"0x%08x\",\"hook_pc\":\"0x080050b4\",\"role\":\"%s\",\"hex\":\"",s->frame,s->base,s->caller,s->base==0x020205a0u?"player":"unknown");
        write_hex(fp,s->bytes,TRACE_ACTOR_SIZE);
        fprintf(fp,"\"}%s\n",i+1<spool_actor_snap.total?",":"");
    
    }
    fprintf(fp,"  ],\n  \"write_overflow\":%llu,\n  \"memory_writes\":[\n",(unsigned long long)write_overflow);
    for (uint64_t i=0;i<spool_writes.total;i++) {
        TraceWrite row;
        if(fread(&row,sizeof(row),1,spool_writes.fp)!=1){spool_error=true;break;}

        TraceWrite *w=&row;
        fprintf(fp,"    {\"frame\":%u,\"pc\":\"0x%08x\",\"opcode\":\"0x%08x\",\"address\":\"0x%08x\",\"before\":%u,\"after\":%u,\"width\":%u,\"thumb\":%s}%s\n",w->frame,w->pc,w->opcode,w->address,w->before,w->after,w->width,w->thumb?"true":"false",i+1<spool_writes.total?",":"");
    
    }
    fprintf(fp,"  ],\n  \"vram_overflow\":%u,\n  \"oam_overflow\":%u,\n  \"obj_vram_snapshots\":[\n",vram_overflow,oam_overflow);
    for (uint64_t i=0;i<spool_vram_snap.total;i++) {
        TraceVram row;
        if(fread(&row,sizeof(row),1,spool_vram_snap.fp)!=1){spool_error=true;break;}

        fprintf(fp,"    {\"frame\":%u,\"index\":%u,\"hex\":\"",row.frame,(unsigned)i);
        write_hex(fp,row.bytes,32768);
        fprintf(fp,"\"}%s\n",i+1<spool_vram_snap.total?",":"");
    
    }
    fprintf(fp,"  ],\n  \"oam_frames\":[\n");
    for (uint64_t i=0;i<spool_oam_snap.total;i++) {
        TraceOam row;
        if(fread(&row,sizeof(row),1,spool_oam_snap.fp)!=1){spool_error=true;break;}

        TraceOam *s=&row;
        fprintf(fp,"    {\"frame\":%u,\"vram_index\":",s->frame);
        if(s->vram_index==UINT32_MAX) fputs("null",fp); else fprintf(fp,"%u",s->vram_index);
        fprintf(fp,",\"dispcnt\":%u,\"oam_hex\":\"",s->dispcnt);
        write_hex(fp,s->oam,1024); fputs("\",\"palette_hex\":\"",fp);
        write_hex(fp,s->palette,512); fprintf(fp,"\"}%s\n",i+1<spool_oam_snap.total?",":"");
    
    }
    fprintf(fp,"  ],\n  \"research_frames\":[\n");
    for(uint64_t i=0;i<spool_research.total;i++){
      TraceResearch row;
      if(fread(&row,sizeof(row),1,spool_research.fp)!=1){spool_error=true;break;}
      fprintf(fp,"    {\"frame\":%u,\"step\":%u,\"elapsed\":%u,\"input_mask\":%u,\"step_duration\":%u,\"held\":%u,\"previous\":%u,\"pressed\":%u,\"released\":%u,\"pressed_copy\":%u,\"rgb565\":\"",row.frame,row.step,row.elapsed,row.mask,row.duration,row.watch[0],row.watch[1],row.watch[2],row.watch[3],row.watch[4]);
      write_hex(fp,row.rgb565,sizeof(row.rgb565));
      fprintf(fp,"\"}%s\n",i+1<spool_research.total?",":"");
    }
    fprintf(fp,"  ],\n  \"bg_banks\":[\n");
    for(uint64_t i=0;i<spool_bg_bank.total;i++){
      TraceBgBank row;
      if(fread(&row,sizeof(row),1,spool_bg_bank.fp)!=1){spool_error=true;break;}
      fprintf(fp,"    {\"frame\":%u,\"index\":%u,\"vram_hex\":\"",row.frame,row.index);
      write_hex(fp,row.vram,sizeof(row.vram));fputs("\",\"palette_hex\":\"",fp);
      write_hex(fp,row.palette,sizeof(row.palette));fprintf(fp,"\"}%s\n",i+1<spool_bg_bank.total?",":"");
    }
    fprintf(fp,"  ],\n  \"bg_frames\":[\n");
    for(uint64_t i=0;i<spool_bg_frame.total;i++){
      TraceBgFrame row;
      if(fread(&row,sizeof(row),1,spool_bg_frame.fp)!=1){spool_error=true;break;}
      fprintf(fp,"    {\"frame\":%u,\"index\":%u,\"dispcnt\":%u,\"control\":[%u,%u,%u,%u],\"scroll\":[%u,%u,%u,%u,%u,%u,%u,%u]}%s\n",row.frame,row.index,row.dispcnt,row.control[0],row.control[1],row.control[2],row.control[3],row.scroll[0],row.scroll[1],row.scroll[2],row.scroll[3],row.scroll[4],row.scroll[5],row.scroll[6],row.scroll[7],i+1<spool_bg_frame.total?",":"");
    }
    fprintf(fp,"  ],\n  \"audio_overflow\":%llu,\n  \"audio_events\":[\n",(unsigned long long)audio_overflow);
    for(uint64_t i=0;i<spool_audio.total;i++){
      TraceAudio row;if(fread(&row,sizeof(row),1,spool_audio.fp)!=1){spool_error=true;break;}
      fprintf(fp,"    {\"frame\":%u,\"pc\":\"0x%08x\",\"address\":\"0x%08x\",\"value\":%u,\"width\":%u,\"thumb\":%s}%s\n",row.frame,row.pc,row.address,row.value,row.width,row.thumb?"true":"false",i+1<spool_audio.total?",":"");
    }
    fprintf(fp,"  ],\n  \"combat_overflow\":%llu,\n  \"combat_events\":[\n",(unsigned long long)combat_overflow);
    for(uint64_t k=0;k<spool_combat.total;k++){
      TraceCombat r;if(fread(&r,sizeof(r),1,spool_combat.fp)!=1){spool_error=true;break;}
      fprintf(fp,"    {\"frame\":%u,\"pc\":\"0x%08x\",\"lr\":\"0x%08x\",\"opcode\":\"0x%08x\",\"target\":\"0x%08x\",\"r1\":%u,\"r2\":%u,\"r3\":%u,\"rng\":%u,\"target_hex\":\"",r.frame,r.pc,r.lr,r.opcode,r.r[0],r.r[1],r.r[2],r.r[3],r.rng);
      write_hex(fp,r.target,sizeof(r.target));fputs("\",\"other_hex\":\"",fp);if(r.other_valid)write_hex(fp,r.other,sizeof(r.other));fprintf(fp,"\"}%s\n",k+1<spool_combat.total?",":"");
    }
    fprintf(fp,"  ]\n}\n");
    bool success = ferror(fp) == 0 && !spool_error;
    if (fclose(fp) != 0) success = false;
    close_spools();
    return success ? JNI_TRUE : JNI_FALSE;
}
