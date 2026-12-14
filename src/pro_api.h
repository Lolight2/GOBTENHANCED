/* Minimal PRO-B10 SystemControl API, declared from the PRO-B10 tag of
 * PSP-Archive/procfw (include/systemctrl.h). Imported by pro_imports.S with
 * the exact PRO-B10 SystemCtrlForKernel NIDs, so no third-party CFW SDK
 * library (whose NIDs may follow ARK) is linked. */
#ifndef GOBT_PRO_API_H
#define GOBT_PRO_API_H

#include <psptypes.h>

typedef struct SceModule2 {
    struct SceModule2 *next;
    unsigned short attribute;
    unsigned char version[2];
    char modname[27];
    char terminal;
    unsigned int unknown1;
    unsigned int unknown2;
    SceUID modid;
    unsigned int unknown3[2];
    u32 mpid_text;
    u32 mpid_data;
    void *ent_top;
    unsigned int ent_size;
    void *stub_top;
    unsigned int stub_size;
    unsigned int unknown4[5];
    unsigned int entry_addr;
    unsigned int gp_value;
    unsigned int text_addr;
    unsigned int text_size;
    unsigned int data_size;
    unsigned int bss_size;
    unsigned int nsegment;
    unsigned int segmentaddr[4];
    unsigned int segmentsize[4];
} SceModule2;

typedef int (*STMOD_HANDLER)(SceModule2 *);

u32 sctrlHENFindFunction(char *modname, char *libname, u32 nid);
STMOD_HANDLER sctrlHENSetStartModuleHandler(STMOD_HANDLER handler);

#endif
