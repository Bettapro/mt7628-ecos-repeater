#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
typedef unsigned int cyg_flashaddr_t;
typedef struct { unsigned int block_size,blocks; } block_info_t;
typedef struct { unsigned int start,end,num_block_infos; block_info_t *block_info; } cyg_flash_info_t;
static unsigned char flashmem[0x200000];
static block_info_t blocks={65536,32};
static cyg_flash_info_t geometry={0,0x1fffff,1,&blocks};
static int erases,programs,fail_program,corrupt_payload,bad_geometry;
static unsigned int last_program;
static const char *rb_error="none",*rb_state="idle";
#define RB_MAX_PAYLOAD (1024U*1024U)
static int diag_printf(const char *format,...) { return 0; }
static void watchdog_tmr_func(void) {}
static void wd_hw_feed(void) {}
static int cyg_flash_get_info(int index,cyg_flash_info_t *info) { *info=geometry; if(bad_geometry)info->end++;return 0; }
static int cyg_flash_erase(unsigned int addr,unsigned int len,cyg_flashaddr_t *error) { assert(addr>=0x50000 && len && addr+len<=0x200000);erases++;memset(flashmem+addr,255,len);return 0; }
static int cyg_flash_program(unsigned int addr,const void *source,unsigned int len,cyg_flashaddr_t *error) {
 unsigned int i;const unsigned char *p=source;assert(addr>=0x50000 && len && addr+len<=0x200000);
 programs++;last_program=addr;if(fail_program && programs==fail_program)return -1;
 for(i=0;i<len;i++){assert((flashmem[addr+i]&p[i])==p[i]);flashmem[addr+i]&=p[i];}
 if(corrupt_payload && addr>0x50000)flashmem[addr]^=1;
 return 0;
}
static int cyg_flash_read(unsigned int addr,void *dest,unsigned int len,cyg_flashaddr_t *error) { assert(addr+len<=0x200000);memcpy(dest,flashmem+addr,len);return 0; }
/* IMPLEMENTATION */
/* B10: the "install incomplete" flag is raised only when an erase changes something */
int main(void) {
 unsigned int i;
 /* firmware area already blank: erased, but nothing lost */
 memset(flashmem,0xff,sizeof(flashmem));rb_fw_incomplete=0;erases=0;
 assert(rb_flash_geometry(755688,1)==0);assert(erases==12);assert(rb_fw_incomplete==0);
 /* one data byte in the last block that is erased */
 memset(flashmem,0xff,sizeof(flashmem));flashmem[0x50000+12*0x10000-1]=0xfe;rb_fw_incomplete=0;erases=0;
 assert(rb_flash_geometry(755688,1)==0);assert(rb_fw_incomplete==1);
 /* data in the first block: the flag is up before the first erase (a failed erase keeps it) */
 for(i=0;i<sizeof(flashmem);i++){flashmem[i]=(i*13+7)&255;}rb_fw_incomplete=0;erases=0;
 assert(rb_flash_geometry(755688,1)==0);assert(rb_fw_incomplete==1);assert(erases==12);
 /* dry run never touches the flag */
 rb_fw_incomplete=0;assert(rb_flash_geometry(755688,0)==0);assert(rb_fw_incomplete==0);
 puts("PASS: ramboot raises the incomplete flag only for a block that is not blank");return 0;
}
