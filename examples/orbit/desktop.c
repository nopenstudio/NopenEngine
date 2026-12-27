#define _GNU_SOURCE
#include "orbit.h"
#include "utf8.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void persist(const orbit_host *a)
{
    if (!a->notes_file)
        return;
    char temporary[PATH_MAX];
    int length=snprintf(temporary,sizeof(temporary),"%s.XXXXXX",a->notes_file);
    if (length<0 || (size_t)length>=sizeof(temporary))
        return;
    int fd=mkstemp(temporary);
    if (fd<0)
        return;
    FILE *file=fdopen(fd,"w");
    int ok=file!=NULL;
    if (file) {
        for (unsigned i=0;i<a->note_count && ok;++i)
            ok=fprintf(file,"%u\t%s\n",a->notes[i].done,a->notes[i].text)>0;
        ok=fflush(file)==0 && ok;
        if (ok) ok=fsync(fd)==0;
        ok=fclose(file)==0 && ok;
    } else {
        close(fd);
    }
    if (!ok || rename(temporary,a->notes_file)<0)
        unlink(temporary);
}

void orbit_notes_load(orbit_host *a)
{
    if (!a->notes_file)
        return;
    int fd=open(a->notes_file,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    struct stat info;
    if (fd<0)
        return;
    if (fstat(fd,&info)<0 || !S_ISREG(info.st_mode) || info.st_size>ORBIT_NOTES*(ORBIT_NOTE_BYTES+3)) {
        close(fd);
        return;
    }
    FILE *file=fdopen(fd,"r");
    if (!file) {
        close(fd);
        return;
    }
    char row[ORBIT_NOTE_BYTES+4];
    while (a->note_count<ORBIT_NOTES && fgets(row,sizeof(row),file)) {
        size_t bytes=strlen(row);
        if (bytes<4 || row[bytes-1]!='\n' || row[1]!='\t' || (row[0]<'0' || row[0]>'2') ||
            !nui_utf8_line(row+2,(uint32_t)bytes-3))
            continue;
        row[bytes-1]=0;
        orbit_note *note=&a->notes[a->note_count++];
        note->done=(unsigned)(row[0]-'0');
        memcpy(note->text,row+2,bytes-2);
    }
    fclose(file);
}

void orbit_notes_sync(orbit_host *a)
{
    for (unsigned row=0;row<3;++row) {
        struct npi_message nearest={.op=ORBIT_NOTE_SNAPSHOT,.a=row};
        if (row<a->note_count) {
            const orbit_note *note=&a->notes[a->note_count-row-1];
            nearest.b=note->done==1;
            const char *text=note->text;
            unsigned bytes=(unsigned)strlen(text);
            if (bytes>=sizeof(nearest.text)) {
                bytes=sizeof(nearest.text)-1;
                while (((unsigned char)text[bytes]&0xc0u)==0x80u) --bytes;
            }
            memcpy(nearest.text,text,bytes);
        }
        orbit_send_job(a,0,&nearest);
    }
}

void orbit_note_fragment(orbit_host *a,const struct npi_message *packet)
{
    if (!packet->a || packet->a>ORBIT_NOTE_BYTES || packet->b>=packet->a)
        return;
    if (!packet->b) {
        a->note_pending=0;
        a->note_sequence=packet->serial;
    }
    if (packet->serial!=a->note_sequence || packet->b!=a->note_pending)
        return;
    unsigned bytes=packet->a-packet->b;
    if (bytes>sizeof(packet->text)) bytes=sizeof(packet->text);
    memcpy(a->note_input+packet->b,packet->text,bytes);
    a->note_pending+=bytes;
    if (a->note_pending!=packet->a || !nui_utf8_line(a->note_input,packet->a))
        return;
    orbit_note_add(a, a->note_input, packet->a);
    a->note_pending = 0;
}

void orbit_note_add(orbit_host *a, const char *text, uint32_t bytes)
{
    if (!bytes || bytes > ORBIT_NOTE_BYTES || !nui_utf8_line(text, bytes))
        return;
    if (a->note_count==ORBIT_NOTES) {
        memmove(a->notes,a->notes+1,(ORBIT_NOTES-1)*sizeof(a->notes[0]));
        --a->note_count;
    }
    orbit_note *note=&a->notes[a->note_count++];
    memcpy(note->text, text, bytes);
    note->text[bytes] = 0;
    note->done = 0;
    a->note_scroll = 0;
    persist(a);
    orbit_notes_sync(a);
    a->model.changed=1;
}

void orbit_note_toggle(orbit_host *a,unsigned row)
{
    if (row+a->note_scroll>=a->note_count)
        return;
    orbit_note *note = &a->notes[a->note_count-row-a->note_scroll-1];
    note->done = note->done == 1 ? 0 : 1;
    persist(a);
    orbit_notes_sync(a);
    a->model.changed=1;
}

void orbit_note_active(orbit_host *a, unsigned row)
{
    if (row + a->note_scroll >= a->note_count)
        return;
    orbit_note *note = &a->notes[a->note_count - row - a->note_scroll - 1];
    note->done = note->done == 2 ? 0 : 2;
    persist(a);
    orbit_notes_sync(a);
    a->model.changed = 1;
}

static int folded(const char *s,char out[192])
{
    size_t size=strlen(s);
    if (size>192)
        return 0;
    uint32_t pos=0, cursor=0;
    while (pos<size && cursor<191) {
        uint32_t ch=nui_utf8_next(s,(uint32_t)size,&pos);
        if (ch>='A' && ch<='Z') ch+='a'-'A';
        switch (ch) {
        case 0x130: case 0x131: ch='i'; break;
        case 0x15e: case 0x15f: ch='s'; break;
        case 0xc7: case 0xe7: ch='c'; break;
        case 0xd6: case 0xf6: ch='o'; break;
        case 0xdc: case 0xfc: ch='u'; break;
        case 0x11e: case 0x11f: ch='g'; break;
        default: break;
        }
        out[cursor++]=ch<128?(char)ch:'?';
    }
    out[cursor]=0;
    return 1;
}

int orbit_search_matches(const orbit_host *a,const char *name)
{
    char row[192],query[192];
    return folded(name,row) && folded(a->search,query) && strstr(row,query)!=NULL;
}

int orbit_task_row(const orbit_host *a,unsigned offset)
{
    for (int i=0;i<ORBIT_APPS;++i)
        if (a->jobs[i].life!=ORBIT_OFF && orbit_search_matches(a,orbit_app_names[i])) {
            if (!offset)
                return i;
            --offset;
        }
    return -1;
}

/* Parse after the last ')' so a process name can contain spaces or ')'. */
int orbit_proc_read(pid_t pid,uint64_t *ticks,uint64_t *rss)
{
    char name[64], line[1024];
    snprintf(name,sizeof(name),"/proc/%ld/stat",(long)pid);
    FILE *f=fopen(name,"r");
    if (!f)
        return 0;
    char *end=fgets(line,sizeof(line),f)?strrchr(line,')'):NULL;
    fclose(f);
    if (!end || end[1]!=' ')
        return 0;
    char *field=end+2;
    unsigned long long user=0,system=0;
    for (unsigned n=3;n<=24;++n) {
        if (!*field) return 0;
        if (n==14) user=strtoull(field,NULL,10);
        if (n==15) system=strtoull(field,NULL,10);
        if (n==24) {
            long long pages=strtoll(field,NULL,10);
            long bytes=sysconf(_SC_PAGESIZE);
            *ticks=user+system;
            *rss=pages>0 && bytes>0?(uint64_t)pages*(uint64_t)bytes:0;
            return 1;
        }
        field=strchr(field,' ');
        if (!field) return 0;
        ++field;
    }
    return 0;
}

void orbit_process_sample(orbit_host *a,uint64_t now)
{
    long clock_ticks=sysconf(_SC_CLK_TCK);
    for (int i=0;i<ORBIT_APPS;++i) {
        orbit_process *p=&a->jobs[i];
        uint64_t ticks,rss;
        if (p->pid<=0 || !orbit_proc_read(p->pid,&ticks,&rss))
            continue;
        if (p->stats_at && now>p->stats_at && clock_ticks>0 && ticks>=p->ticks) {
            uint64_t percentage=(ticks-p->ticks)*100000/((now-p->stats_at)*(uint64_t)clock_ticks);
            p->cpu_percent=p->life==ORBIT_FROZEN?0:(unsigned)percentage;
        }
        p->stats_at=now;
        p->ticks=ticks;
        p->rss=rss;
    }
}
