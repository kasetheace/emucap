/* Host-only smoke test. Fake JNI string methods; actual recorder code. */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <jni.h>
#include "../src/emucap_trace.h"
extern JNIEXPORT jboolean JNICALL Java_com_sky_SkyEmu_EnhancedNativeActivity_emucapStartTrace(JNIEnv*,jobject,jstring);
extern JNIEXPORT jboolean JNICALL Java_com_sky_SkyEmu_EnhancedNativeActivity_emucapStopTrace(JNIEnv*,jobject,jstring);
static const char *get_string(JNIEnv *env,jstring s,jboolean *copy){(void)env;if(copy)*copy=JNI_FALSE;return (const char*)s;}
static void release_string(JNIEnv *env,jstring s,const char *p){(void)env;(void)s;(void)p;}
static const struct JNINativeInterface_ table={.GetStringUTFChars=get_string,.ReleaseStringUTFChars=release_string};
static uint8_t rom[0x1000000],ewram[0x40000],iwram[0x8000],vram[32768],oam[1024],pal[512];
int main(void){
    JNIEnv env=&table;
    uint32_t regs[16]={0};
    memcpy(rom+0xac,"BDVE",4);
    assert(Java_com_sky_SkyEmu_EnhancedNativeActivity_emucapStartTrace(&env,0,(jstring)"/tmp"));
    emucap_trace_on_frame(rom,sizeof rom,ewram,iwram,vram,oam,pal,0x1040);
    regs[0]=0x020205a0;regs[14]=0x08003169;
    ewram[0x205b0]=0x45;ewram[0x205b1]=0x72;ewram[0x205b2]=0x01;ewram[0x205b3]=0x08;
    emucap_trace_on_keys(0x3fe);
    emucap_trace_on_instruction(0x080050b4,0x8008,1,regs,ewram,iwram);
    emucap_trace_writer_context(0x080050b4,0x8008,1);
    emucap_trace_cpu_scope(1);
    emucap_trace_on_write(0x02020646,80,70,2);
    emucap_trace_cpu_scope(0);
    emucap_trace_on_write(0x02020646,70,60,2);
    ewram[0x20646]=70;vram[0]=17;
    emucap_trace_on_frame(rom,sizeof rom,ewram,iwram,vram,oam,pal,0x1040);
    emucap_trace_on_keys(0x3ff);
    emucap_trace_on_frame(rom,sizeof rom,ewram,iwram,vram,oam,pal,0x1040);
    assert(Java_com_sky_SkyEmu_EnhancedNativeActivity_emucapStopTrace(&env,0,(jstring)"/tmp/emucap-smoke.json"));
    return 0;
}
