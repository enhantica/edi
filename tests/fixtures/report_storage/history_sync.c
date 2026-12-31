/* Independent actual-file persistence witness. Pattern: temporary_failure.c.
 * Only an explicitly armed run-owned canonical file/directory can be affected. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <limits.h>
#include <stdatomic.h>
#ifdef __APPLE__
#include <pthread.h>
#include <stdint.h>
#endif
#ifdef __linux__
#include <sys/syscall.h>
#endif
#include "../project_output/fault_interpose.h"
DECLARE_REAL(read);
DECLARE_REAL(fsync);
DECLARE_REAL(rename);
#ifdef __linux__
DECLARE_REAL(fdatasync);
#endif

static const char* control_path;
static const char* receipt_path;
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "History fault counters must be lock-free");

__attribute__((constructor)) static void load_fixture(void) {
    LOAD_REAL(read);
    LOAD_REAL(fsync);
    LOAD_REAL(rename);
#ifdef __linux__
    LOAD_REAL(fdatasync);
#endif
    control_path = fault_setting("EDI_TEST_HISTORY_CONTROL");
    receipt_path = fault_setting("EDI_TEST_HISTORY_RECEIPT");
}

struct control {char mode[16], target[PATH_MAX], release[PATH_MAX];unsigned epoch;};
static _Atomic unsigned read_seen_epoch;
static _Atomic unsigned serial;
/* A descriptor names its file by the real folder, on macOS /private/var for /var. Name a path the same way. */
static void resolve_parent(char *path) {
 char folder[PATH_MAX],real[PATH_MAX];const char *slash=strrchr(path,'/');
 if(!slash || slash==path)return;
 size_t parent=(size_t)(slash-path),name=strlen(slash)+1;
 memcpy(folder,path,parent);folder[parent]=0;
 int fd=open(folder,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
 if(fd<0)return;
 int resolved=fault_descriptor_path(fd,real,sizeof(real));
 close(fd);
 if(!resolved || strlen(real)+name>PATH_MAX)return;
 char last[PATH_MAX];memcpy(last,slash,name);
 memcpy(path,real,strlen(real));memcpy(path+strlen(real),last,name);
}
static int read_control(struct control *out) {
 const char *name=control_path;
 if(!name)return 0;
 int fd=open(name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);if(fd<0)return 0;
 char buffer[PATH_MAX*2+128];ssize_t n=CACHED_REAL(read)(fd,buffer,sizeof(buffer)-1);close(fd);
 if(n<=0)return 0;
 buffer[n]=0;
 char *save=0,*mode=strtok_r(buffer,"\n",&save),*target=strtok_r(0,"\n",&save),*release=strtok_r(0,"\n",&save),*epoch=strtok_r(0,"\n",&save);
 if(!mode || !target || !release || !epoch || strlen(mode)>=sizeof(out->mode) || strlen(target)>=sizeof(out->target) || strlen(release)>=sizeof(out->release) || target[0]!='/' || release[0]!='/')return 0;
 strcpy(out->mode,mode);strcpy(out->target,target);strcpy(out->release,release);out->epoch=0;
 for(;*epoch>='0' && *epoch<='9';++epoch)out->epoch=10*out->epoch+(unsigned)(*epoch-'0');
 resolve_parent(out->target);
 return !strcmp(mode,"hold") || !strcmp(mode,"fail") || !strcmp(mode,"hold_read");
}
static char* text(char* out,const char* value) {
 size_t size=strlen(value);memcpy(out,value,size);return out+size;
}
static char* number_text(char* out,unsigned long long value) {
 return out+fault_unsigned(out,value);
}
static void receipt(const char *phase,const char *operation,const struct control *c,unsigned number) {
 const char *name=receipt_path;if(!name)return;
 int fd=open(name,O_CREAT|O_WRONLY|O_APPEND|O_CLOEXEC|O_NOFOLLOW,0600);if(fd<0)return;
 long tid=(long)getpid();int main_thread=1;
#ifdef __linux__
 tid=(long)syscall(SYS_gettid);main_thread=tid==(long)getpid();
#elif defined(__APPLE__)
 uint64_t native_tid=0;pthread_threadid_np(0,&native_tid);tid=(long)native_tid;main_thread=pthread_main_np();
#endif
 char row[512],*end=text(row,"{\"phase\":\"");
 end=text(text(end,phase),"\",\"operation\":\"");
 end=text(text(end,operation),"\",\"epoch\":");
 end=number_text(end,c->epoch);
 end=number_text(text(end,",\"serial\":"),number);
 end=number_text(text(end,",\"pid\":"),getpid());
 end=number_text(text(end,",\"tid\":"),tid);
 end=number_text(text(end,",\"main_thread\":"),main_thread);
 end=text(text(text(end,",\"mode\":\""),c->mode),"\"}\n");
 (void)write(fd,row,(size_t)(end-row));
 close(fd);
}
static int selected_fd(int fd,const char *target) {
 struct stat st;if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_uid!=geteuid())return 0;
 char actual[PATH_MAX];
 if(!fault_descriptor_path(fd,actual,sizeof(actual)))return 0;
 const char *slash=strrchr(target,'/');if(!slash)return 0;size_t parent=(size_t)(slash-target);
 return !strncmp(actual,target,parent) && actual[parent]=='/' && !strchr(actual+parent+1,'/');
}
/* A read barrier is opt-in for one exact regular owned cache descriptor and
 * one captured control epoch. Unrelated reads return directly without touching
 * their bytes. The original read still owns all output and errno after release. */
static int exact_read_descriptor(int fd,const char *target,struct stat *proof) {
 if(fstat(fd,proof) || !S_ISREG(proof->st_mode) || proof->st_uid!=geteuid())return 0;
 struct stat named;if(lstat(target,&named) || !S_ISREG(named.st_mode)
     || named.st_uid!=geteuid() || named.st_dev!=proof->st_dev || named.st_ino!=proof->st_ino)return 0;
 char actual[PATH_MAX];
 if(!fault_descriptor_path(fd,actual,sizeof(actual)))return 0;
 return !strcmp(actual,target);
}
static void read_descriptor_receipt(const struct control *c,unsigned number,int fd,size_t requested,const struct stat *proof) {
 const char *name=receipt_path;if(!name)return;
 int output=open(name,O_CREAT|O_WRONLY|O_APPEND|O_CLOEXEC|O_NOFOLLOW,0600);if(output<0)return;
 char row[512],*end=text(row,"{\"phase\":\"read_descriptor\",\"operation\":\"read\",\"epoch\":");
 end=number_text(end,c->epoch);
 end=number_text(text(end,",\"serial\":"),number);
 end=number_text(text(end,",\"pid\":"),getpid());
 end=number_text(text(end,",\"fd\":"),fd);
 end=number_text(text(end,",\"device\":"),proof->st_dev);
 end=number_text(text(end,",\"inode\":"),proof->st_ino);
 end=number_text(text(end,",\"requested\":"),requested);
 end=text(end,"}\n");
 (void)write(output,row,(size_t)(end-row));
 close(output);
}
ssize_t FAULT(read)(int fd,void *buffer,size_t count) {
 ssize_t (*original)(int,void*,size_t)=CACHED_REAL(read);int entered_errno=errno;
 if(!control_path || !count)return original(fd,buffer,count);
 struct control c;struct stat proof;
 int selected=read_control(&c) && !strcmp(c.mode,"hold_read") && c.epoch
     && exact_read_descriptor(fd,c.target,&proof);
 if(!selected){errno=entered_errno;return original(fd,buffer,count);}
 unsigned previous=atomic_load(&read_seen_epoch);
 if(previous==c.epoch || !atomic_compare_exchange_strong(&read_seen_epoch,&previous,c.epoch)){errno=entered_errno;return original(fd,buffer,count);}
 unsigned number=atomic_fetch_add(&serial,1)+1;
 receipt("entered","read",&c,number);read_descriptor_receipt(&c,number,fd,count,&proof);
 struct timespec begin,now,pause={0,1000000};clock_gettime(CLOCK_MONOTONIC,&begin);int automatic=0;
 while(access(c.release,F_OK)) {
  clock_gettime(CLOCK_MONOTONIC,&now);
  if(now.tv_sec-begin.tv_sec>=15){automatic=1;break;}
  nanosleep(&pause,0);
 }
 receipt(automatic?"auto_release":"released","read",&c,number);
 errno=entered_errno;ssize_t result=original(fd,buffer,count);int error=errno;
 receipt(result<0?"read_failed":"read_returned","read",&c,number);
 errno=error;return result;
}
INTERPOSE(read)
static unsigned hold_sync(int fd,const char *operation,struct control *captured) {
 struct control c;if(!read_control(&c) || strcmp(c.mode,"hold") || !selected_fd(fd,c.target))return 0;
 *captured=c;unsigned number=atomic_fetch_add(&serial,1)+1;receipt("entered",operation,&c,number);
 struct timespec begin,now,pause={0,1000000};clock_gettime(CLOCK_MONOTONIC,&begin);
 while(access(c.release,F_OK)) {
  clock_gettime(CLOCK_MONOTONIC,&now);
  if(now.tv_sec-begin.tv_sec>=15){receipt("auto_release",operation,&c,number);return number;}
  nanosleep(&pause,0);
 }
 receipt("released",operation,&c,number);return number;
}
int FAULT(fsync)(int fd) {int (*original)(int)=CACHED_REAL(fsync);struct control c;unsigned n=hold_sync(fd,"fsync",&c);int result=original(fd),error=errno;if(n)receipt(result?"sync_failed":"sync_returned","fsync",&c,n);errno=error;return result;}
INTERPOSE(fsync)
#ifdef __linux__
int FAULT(fdatasync)(int fd) {int (*original)(int)=CACHED_REAL(fdatasync);struct control c;unsigned n=hold_sync(fd,"fdatasync",&c);int result=original(fd),error=errno;if(n)receipt(result?"sync_failed":"sync_returned","fdatasync",&c,n);errno=error;return result;}
INTERPOSE(fdatasync)
#endif
int FAULT(rename)(const char *from,const char *to) {
 int (*original)(const char*,const char*)=CACHED_REAL(rename);struct control c;char named[PATH_MAX];
 if(read_control(&c) && !strcmp(c.mode,"fail") && strlen(to)<sizeof(named) && (strcpy(named,to),resolve_parent(named),!strcmp(c.target,named))) {
  receipt("failed","rename",&c,atomic_fetch_add(&serial,1)+1);errno=EACCES;return -1;
 }
 return original(from,to);
}
INTERPOSE(rename)
