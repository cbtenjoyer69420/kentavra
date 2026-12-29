#ifndef MOD_CATALOG_H
#define MOD_CATALOG_H

typedef struct {
    char name[96], version[32], author[80], description[384];
} ModInfo;
int mod_manifest(const char *set, ModInfo *out);
int mod_catalog(char out[][64], int max);
int mod_has_resources(const char *set);
int mod_suit_hidden(const char *set);
int mod_show_suit(const char *set, int show);
int mod_visual_active(const char *set);
void mod_visual_set(const char *set);
#endif
