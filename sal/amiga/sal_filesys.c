/* FRF_PSRGB_V0117B_AMIGA_BROWSER
 *
 * libnix/POSIX directory layer with Amiga path semantics.
 * The old port trusted dirent.d_type; on Amiga that can be absent, causing
 * every directory to be treated as a normal file and therefore hidden by the
 * ROM-extension filter.  This version stats each entry against the open path.
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include <sal.h>

static char psrgb_open_dir[SAL_MAX_PATH];

static void psrgb_join(char *out, size_t out_size,
                       const char *base, const char *name)
{
    size_t n;
    if(!out || !out_size) return;
    out[0]=0;
    if(base && *base)
    {
        strncpy(out,base,out_size-1);
        out[out_size-1]=0;
    }
    n=strlen(out);
    if(n && out[n-1] != '/' && out[n-1] != ':')
    {
        if(n+1<out_size)
        {
            out[n++]='/';
            out[n]=0;
        }
    }
    if(name && *name && n+1<out_size)
        strncat(out,name,out_size-1-n);
}

s32 sal_DirectoryGetCurrent(s8 *path, u32 size)
{
    return getcwd(path, size) ? SAL_OK : SAL_ERROR;
}

s32 sal_DirectoryCreate(const char *path)
{
    return mkdir(path, 0777) == 0 ? SAL_OK : SAL_ERROR;
}

s32 sal_DirectoryGetItemCount(const char *path, s32 *count_out)
{
    DIR *dir;
    struct dirent *entry;
    s32 count = 0;
    if (!count_out || !path || !(dir = opendir(path))) return SAL_ERROR;
    while ((entry = readdir(dir)) != NULL) { (void)entry; ++count; }
    closedir(dir);
    *count_out = count;
    return SAL_OK;
}

s32 sal_DirectoryOpen(const char *path, struct SAL_DIR *dir)
{
    if (!dir || !path) return SAL_ERROR;
    dir->dir = opendir(path);
    if(!dir->dir) return SAL_ERROR;
    strncpy(psrgb_open_dir,path,sizeof(psrgb_open_dir)-1);
    psrgb_open_dir[sizeof(psrgb_open_dir)-1]=0;
    return SAL_OK;
}

s32 sal_DirectoryClose(struct SAL_DIR *dir)
{
    if (!dir || !dir->dir) return SAL_ERROR;
    closedir(dir->dir);
    dir->dir = NULL;
    psrgb_open_dir[0]=0;
    return SAL_OK;
}

static s32 fill_entry(const char *base, const struct dirent *source,
                      struct SAL_DIRECTORY_ENTRY *dest)
{
    struct stat st;
    char full[SAL_MAX_PATH * 2];
    if (!source || !dest) return SAL_ERROR;

    strncpy(dest->filename, source->d_name, SAL_MAX_PATH - 1);
    dest->filename[SAL_MAX_PATH - 1] = 0;
    strncpy(dest->displayName, source->d_name, SAL_MAX_PATH - 1);
    dest->displayName[SAL_MAX_PATH - 1] = 0;

    psrgb_join(full,sizeof(full),base ? base : "",source->d_name);
    dest->type = (stat(full, &st) == 0 && S_ISDIR(st.st_mode))
               ? SAL_FILE_TYPE_DIRECTORY : SAL_FILE_TYPE_FILE;
    return SAL_OK;
}

s32 sal_DirectoryRead(struct SAL_DIR *dir, struct SAL_DIRECTORY_ENTRY *entry)
{
    struct dirent *source;
    if (!dir || !dir->dir || !entry) return SAL_ERROR;
    source = readdir(dir->dir);
    if (!source) return SAL_ERROR;
    return fill_entry(psrgb_open_dir,source,entry);
}

s32 sal_DirectoryGet(const char *path, struct SAL_DIRECTORY_ENTRY *entries,
                     s32 start_index, s32 count)
{
    DIR *dir;
    struct dirent *source;
    s32 index = 0, written = 0;
    if (!entries || count < 0 || !path || !(dir = opendir(path))) return SAL_ERROR;
    while ((source = readdir(dir)) != NULL && written < count)
    {
        if (index++ < start_index) continue;
        fill_entry(path, source, &entries[written++]);
    }
    closedir(dir);
    return written;
}

void sal_DirectoryGetParent(s8 *path)
{
    char *slash;
    char *colon;
    size_t len;

    if (!path || !*path) return;

    len=strlen(path);
    while(len>0 && path[len-1]=='/')
        path[--len]=0;

    /* Already at an Amiga volume/assign root, e.g. DH0: or PROGDIR:. */
    colon=strrchr(path,':');
    if(colon && colon[1]==0)
        return;

    slash=strrchr(path,'/');
    if(slash)
    {
        *slash=0;
        return;
    }

    /* DH0:Games -> DH0: ; PROGDIR:ROMs -> PROGDIR: */
    if(colon)
    {
        colon[1]=0;
        return;
    }

    /* Fallback for a plain relative path. */
    path[0]=0;
}
