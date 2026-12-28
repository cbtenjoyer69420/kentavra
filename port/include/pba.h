/* A squad suit is a per-mission instance. No changes to the shared class tables. */
#ifndef PORT_PBA_H
#define PORT_PBA_H
#include <stdint.h>

/* Byte fields only. V8 recordings keep this resolved kit even when its mod
 * is edited or removed. The pack name selects optional external pictures. */
/* The original model number occupies the low nibble. Carry both optional
 * pairs in the spare bits of the V8 byte so old kits remain two by two. */
enum { PBA_MODEL_MASK = 15, PBA_REAR_LEGS = 16, PBA_LOWER_ARMS = 32 };
typedef struct {
    char name[64];
    uint8_t base, rig, weapon[4], equipment;
    uint8_t speed, armor, energy;
} PbaSpec;

static inline unsigned pba_model(const PbaSpec *p) { return p->rig & PBA_MODEL_MASK; }
static inline unsigned pba_arms(const PbaSpec *p) { return p->rig & PBA_LOWER_ARMS ? 4 : 2; }
static inline unsigned pba_legs(const PbaSpec *p) { return p->rig & PBA_REAR_LEGS ? 4 : 2; }

static inline int pba_name_valid(const char *s)
{
    for (int i = 0; i < 64; i++) {
        unsigned char c = s[i];
        if (!c)
            return i > 0 && s[i-1] != ' ';
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
              (c >= 'a' && c <= 'z') || c == '-' || c == '_' || (i && c == ' ')))
            return 0;
    }
    return 0;
}

static inline int pba_valid(const PbaSpec *p)
{
    if (!pba_name_valid(p->name) || p->base > 3 || pba_model(p) > 10 || p->equipment > 11 ||
        (p->rig & ~(PBA_MODEL_MASK | PBA_REAR_LEGS | PBA_LOWER_ARMS)) ||
        p->speed < 25 || p->speed > 200 || p->armor < 25 || p->armor > 250 ||
        p->energy < 25 || p->energy > 250 || !p->weapon[0])
        return 0;
    for (int i = 0; i < 4; i++) {
        unsigned w = p->weapon[i];
        if (w > 17) return 0;
        /* Full-arm weapons occupy both slots on the same arm. */
        if ((w == 10 || (w >= 12 && w <= 14)) && ((i & 1) || p->weapon[i+1])) return 0;
    }
    return 1;
}

enum { PBA_MEMBERS = 4 };
typedef struct { PbaSpec member[PBA_MEMBERS]; } PbaLoadout;

static inline int pba_any(const PbaLoadout *kit)
{
    for (int i = 0; i < PBA_MEMBERS; i++)
        if (kit->member[i].name[0]) return 1;
    return 0;
}

static inline int pba_loadout_valid(const PbaLoadout *kit)
{
    for (int i = 0; i < PBA_MEMBERS; i++)
        if (kit->member[i].name[0] && !pba_valid(&kit->member[i])) return 0;
    return pba_any(kit);
}

extern PbaLoadout port_pba_next, port_pba_active;
extern int port_pba_entity[PBA_MEMBERS];
void port_pba_scale(unsigned char *record, int member);
int port_pba_read(const char *name, PbaSpec *out);
int port_pba_folders(char out[][64], int max);
#endif
