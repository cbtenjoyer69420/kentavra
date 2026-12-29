/* Replay controls must round-trip independently of the mission controls. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#include "platform.h"
#include "keys.h"
#include "player_controls.h"

int port_mouselook=1, port_game_dialog_up, port_game_options_up;
long game_paused_menu;
unsigned char game_in_mission;
uint64_t port_now_us(void) { return 100; }

static FILE *settings;

static void read_key(const char *key, char *out, int size)
{
    char line[256];
    size_t n = strlen(key);
    rewind(settings);
    while (fgets(line,sizeof line,settings))
        if (!strncmp(line,key,n) && line[n]=='=') {
            line[strcspn(line,"\r\n")]=0;
            SDL_strlcpy(out,line+n+1,size);
            return;
        }
}

static int index_of(int code)
{
    for (int i=0; i<replay_keys_count(); i++)
        if (replay_keys_get(i,0)==code) return i;
    return -1;
}

#define CHECK(c) do { if (!(c)) { fprintf(stderr,"failed at %d: %s\n",__LINE__,#c); return 1; } } while (0)
int main(void)
{
    settings=tmpfile();
    CHECK(settings);
    port_keys_load(read_key);
    /* The Advanced modifier must never send DOS Shift (automatic leaps). */
    CHECK(port_keys_translate(SDL_SCANCODE_LSHIFT)==SDL_SCANCODE_LSHIFT);
    port_keys_mission_frame();
    CHECK(port_keys_translate(SDL_SCANCODE_LSHIFT)==PORT_KEY_RUN);
    CHECK(port_keys_translate(SDL_SCANCODE_RSHIFT)==SDL_SCANCODE_RSHIFT);
    CHECK(port_keys_translate(SDL_SCANCODE_X)==PORT_KEY_PLUS_LOOK);
    CHECK(port_keys_translate(PORT_KEY_MOUSE_4)==PORT_KEY_MOUSELOOK_HOLD);
    CHECK(port_keys_translate(PORT_KEY_MOUSE_MIDDLE)==PORT_KEY_MOUSELOOK);
    int run=-1, look=-1;
    for (int i=0;i<port_keys_count();i++) {
        if (port_keys_get(i,0)==SDL_SCANCODE_LSHIFT) run=i;
        if (port_keys_get(i,0)==SDL_SCANCODE_X) look=i;
    }
    CHECK(run>=0 && look>=0 && port_keys_set(run,0,SDL_SCANCODE_X)==look);
    CHECK(port_keys_translate(SDL_SCANCODE_X)==PORT_KEY_RUN);
    CHECK(port_keys_translate(SDL_SCANCODE_LSHIFT)==PORT_KEY_PLUS_LOOK);
    CHECK(plus_run_speed(90*65536)==130*65536+32768);
    CHECK(plus_run_speed(0)==0);
    CHECK(plus_heading(65000,536,0)==0 && plus_heading(0,0,-1)==65535);
    CHECK(plus_heading(100,16000,20000)==36100);
    CHECK(plus_pitch(6000,20000)==6127 && plus_pitch(-7000,-20000)==-7187);
    CHECK(plus_pitch(80,-200)==-120);
    int pause=index_of(SDL_SCANCODE_SPACE), video=index_of(SDL_SCANCODE_V), fly=index_of(SDL_SCANCODE_W);
    CHECK(pause>=0 && video>=0 && fly>=0);
    int png=index_of(SDL_SCANCODE_F12);
    CHECK(png>=0 && replay_keys_translate(SDL_SCANCODE_F12)==SDL_SCANCODE_F12);
    CHECK(replay_keys_translate(SDL_SCANCODE_KP_ENTER)==SDL_SCANCODE_RETURN);
    CHECK(replay_keys_set(png,0,SDL_SCANCODE_F9)==-1);
    CHECK(!replay_keys_translate(SDL_SCANCODE_F12));
    int mission=port_keys_bound("forward",0);
    CHECK(replay_keys_set(video,0,SDL_SCANCODE_SPACE)==pause);
    CHECK(replay_keys_translate(SDL_SCANCODE_V)==SDL_SCANCODE_SPACE);
    CHECK(replay_keys_translate(SDL_SCANCODE_SPACE)==SDL_SCANCODE_V);
    CHECK(replay_keys_set(fly,1,PORT_KEY_MOUSE_4)==-1);
    CHECK(replay_keys_set(fly,0,SDL_SCANCODE_COMMA)>=0);
    CHECK(replay_keys_set(video,1,SDL_SCANCODE_F2)==-2);
    CHECK(replay_keys_set(video,1,SDL_SCANCODE_ESCAPE)==-2);
    CHECK(replay_keys_set(pause,1,0)==-1);
    int gesture=-1;
    for (int i=0;i<port_keys_count();i++)
        if (!strcmp(port_keys_label(i),"PBA gesture 8")) gesture=i;
    CHECK(gesture>=0 && !port_keys_get(gesture,0));
    CHECK(port_keys_set(gesture,0,SDL_SCANCODE_J)==-1);
    CHECK(port_keys_translate(SDL_SCANCODE_J)==PORT_KEY_GESTURE8);
    port_keys_save(settings);
    port_keys_reset();
    CHECK(port_keys_translate(SDL_SCANCODE_J)==SDL_SCANCODE_J);
    replay_keys_reset();
    CHECK(replay_keys_translate(SDL_SCANCODE_SPACE)==SDL_SCANCODE_SPACE);
    port_keys_load(read_key);
    CHECK(port_keys_translate(SDL_SCANCODE_J)==PORT_KEY_GESTURE8);
    CHECK(replay_keys_translate(SDL_SCANCODE_SPACE)==SDL_SCANCODE_V);
    CHECK(replay_keys_translate(SDL_SCANCODE_P)==0);
    CHECK(replay_keys_translate(SDL_SCANCODE_F9)==SDL_SCANCODE_F12);
    CHECK(replay_keys_translate(SDL_SCANCODE_PAUSE)==SDL_SCANCODE_SPACE);
    CHECK(replay_keys_translate(SDL_SCANCODE_COMMA)==SDL_SCANCODE_W);
    CHECK(replay_keys_translate(PORT_KEY_MOUSE_4)==SDL_SCANCODE_W);
    CHECK(port_keys_bound("forward",0)==mission);
    CHECK(port_keys_translate(SDL_SCANCODE_X)==PORT_KEY_RUN);
    CHECK(port_keys_translate(SDL_SCANCODE_LSHIFT)==PORT_KEY_PLUS_LOOK);
    port_mouselook=0;
    port_keys_reset();
    CHECK(replay_keys_translate(SDL_SCANCODE_V)==SDL_SCANCODE_SPACE);
    CHECK(port_keys_translate(SDL_SCANCODE_LSHIFT)==SDL_SCANCODE_LSHIFT);
    CHECK(port_keys_translate(SDL_SCANCODE_X)==SDL_SCANCODE_X);
    CHECK(!port_keys_bound("plus_look",-1) && !port_keys_bound("run",-1));
    fclose(settings);
    settings=tmpfile();
    CHECK(settings);
    port_mouselook=1;
    fputs("advkey.gimbal=K\nadvkey.fire=Mouse 4\nadvkey.mouselook=none\n",settings);
    port_keys_load(read_key);
    CHECK(port_keys_translate(SDL_SCANCODE_K)==PORT_KEY_PLUS_LOOK);
    CHECK(port_keys_translate(SDL_SCANCODE_LSHIFT)==PORT_KEY_RUN);
    CHECK(port_keys_translate(PORT_KEY_MOUSE_4)==SDL_SCANCODE_5);
    CHECK(!port_keys_bound("mouselook_hold",-1) && !port_keys_bound("mouselook",-1));
    fclose(settings);
    return 0;
}
