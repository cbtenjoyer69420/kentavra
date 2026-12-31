/* A mod.json is a flat UTF-8 object of strings. Only display fields are
 * interpreted. Never treat manifest text as a file name or launch option. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#include "sharp3d.h"
#include "mod_catalog.h"
#include "platform.h"
#include "pba.h"
extern char port_user_dir[1024];

static const char *space(const char *s)
{
    return s + strspn(s," \t\r\n");
}

static int string_value(const char **cursor, char *out, size_t size)
{
    const char *s = space(*cursor);
    if (*s++ != '"') return 0;
    size_t used = 0;
    while (*s != '"') {
        unsigned char c = *s++;
        if (c < 32) return 0;
        if (c == '\\') {
            c = *s++;
            if (!c) return 0;
            if (c == 'u') {
                unsigned code = 0;
                for (int i=0; i<4; ++i) {
                    const char *digits = "0123456789abcdef";
                    if (!*s) return 0;
                    const char *d = strchr(digits,SDL_tolower((unsigned char)*s++));
                    if (!d) return 0;
                    code = code * 16 + (unsigned)(d-digits);
                }
                c = code < 32 ? ' ' : code < 127 ? code : '?';
            } else if (strchr("bfnrt",c)) c = ' ';
            else if (!strchr("\"/\\",c)) return 0;
        } else if (c >= 128) {
            /* The menu font is printable ASCII. Use one fallback per glyph. */
            while (((unsigned char)*s & 0xc0) == 0x80) ++s;
            c = '?';
        }
        if (used+1 < size) out[used++] = c;
    }
    out[used] = 0;
    *cursor = space(s+1);
    return 1;
}

static int parse_manifest(const char *p, ModInfo *out)
{
    if (!strncmp(p,"\xef\xbb\xbf",3)) p += 3;
    p = space(p);
    if (*p++ != '{') return 0;
    for (;;) {
        char key[64], value[384];
        if (!string_value(&p,key,sizeof key) || *p++ != ':' ||
            !string_value(&p,value,sizeof value)) return 0;
        if (!strcmp(key,"name")) SDL_strlcpy(out->name,value,sizeof out->name);
        if (!strcmp(key,"version")) SDL_strlcpy(out->version,value,sizeof out->version);
        if (!strcmp(key,"author")) SDL_strlcpy(out->author,value,sizeof out->author);
        if (!strcmp(key,"description")) SDL_strlcpy(out->description,value,sizeof out->description);
        if (*p == '}') return !*space(p+1) && out->name[0];
        if (*p++ != ',') return 0;
    }
}

int mod_manifest(const char *set, ModInfo *out)
{
    char path[1300];
    size_t n;
    *out = (ModInfo){0};
    snprintf(path,sizeof path,"%s/%s",port_mods_dir,set);
    if (port_mod_type(path)!=2) SDL_strlcat(path,".zip",sizeof path);
    SDL_strlcat(path,"/mod.json",sizeof path);
    if (port_mod_type(path)!=1) return 0;
    char *text = port_mod_load(path,&n);
    int ok = text && n <= 16384 && !memchr(text,0,n) && parse_manifest(text,out);
    SDL_free(text);
    if (!ok) *out = (ModInfo){0};
    return ok ? 1 : -1;
}

/* Suit exports can have an empty Resources directory. Do not displace a
 * live pilot or weapon mod for a folder with nothing to override. */
int mod_has_resources(const char *set)
{
    if (!set || !pba_name_valid(set) || !SDL_strcasecmp(set,"off")) return 0;
    char path[1200];
    snprintf(path,sizeof path,"%s/%s/Resources",port_mods_dir,set);
    int count=0;
    char **contents=SDL_GlobDirectory(path,"*",0,&count);
    SDL_free(contents);
    return count>0;
}

/* Visibility only affects Mission Outfitting. Replay assets remain available. */
static int suit_visibility(const char *set, int show)
{
    char path[1200], tmp[1210], list[8192] = "";
    snprintf(path,sizeof path,"%s/hidden-suits.txt",port_user_dir);
    size_t size = 0;
    char *file = SDL_LoadFile(path,&size);
    int hidden = 0;
    if (size >= sizeof list - 66) { SDL_free(file); return 0; }
    for (char *p=file; p && *p;) {
        char *next = p+strcspn(p,"\r\n");
        if (*next) *next++ = 0;
        if (!SDL_strcasecmp(p,set)) hidden = 1;
        else if (pba_name_valid(p)) {
            SDL_strlcat(list,p,sizeof list);
            SDL_strlcat(list,"\n",sizeof list);
        }
        p = next;
    }
    SDL_free(file);
    if (show < 0) return hidden;
    if (!show) {
        SDL_strlcat(list,set,sizeof list);
        SDL_strlcat(list,"\n",sizeof list);
    }
    snprintf(tmp,sizeof tmp,"%s.tmp",path);
    return SDL_SaveFile(tmp,list,strlen(list)) && SDL_RenamePath(tmp,path);
}

int mod_suit_hidden(const char *set) { return suit_visibility(set,-1); }
int mod_show_suit(const char *set, int show) { return suit_visibility(set,show); }
