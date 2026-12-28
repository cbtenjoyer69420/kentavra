/* smoothtest.c -- "tnfree --smooth-test [--gpu N|integrated|discrete] [--model M] [--out DIR] [MOVIE ...]": smooths some of the
 * game's movies to 30 pictures a second with RIFE (videosmooth.c) and writes each as an AVI file
 * to look at: on the left the movie as the game shows it, on the right smoothed (at the movie's
 * own size: a player shows it bigger; JPEG pictures twice as big took 4 times as long).  MOVIE is a name of the game's MOVIE folder (OPENERA) or the path of a .smk file;
 * without any, a few typical ones.  Out goes to the SmoothTest folder next to tnfree.exe, with
 * results.txt: the graphics card and how long it took for each in-between picture.
 *
 * The AVI files are Motion JPEG (no sound), which VLC and the Windows players play. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#include "port.h"
#include "videosmooth.h"

#include "avi.h"

/* ------------------------------------------------------------------ the test */
/* src (w x h RGB) into dst at column x0 of a picture dw wide */
static void put(uint8_t *dst, int dw, int x0, const uint8_t *src, int w, int h)
{
    int y;
    for (y = 0; y < h; y++)
        memcpy(dst + ((size_t)y * dw + x0) * 3, src + (size_t)y * w * 3, (size_t)w * 3);
}

static int file_exists(const char *p)
{
    SDL_PathInfo info;
    return SDL_GetPathInfo(p, &info) && info.type == SDL_PATHTYPE_FILE;
}

/* a movie name of the game's MOVIE folder (on disk or the CD) or a path: its host path */
static int find_movie(const char *arg, char *host, int size)
{
    char dos[300];
    static const char *where[] = { "C:\\TNOVA\\MOVIE\\%s%s", "D:\\MOVIE\\%s%s", "D:\\TNOVA\\MOVIE\\%s%s" };
    const char *ext = SDL_strcasestr(arg, ".smk") ? "" : ".SMK";
    int i;

    if (file_exists(arg)) {
        snprintf(host, size, "%s", arg);
        return 1;
    }
    for (i = 0; i < 3; i++) {
        snprintf(dos, sizeof dos, where[i], arg, ext);
        port_path(dos, host, size);
        if (file_exists(host))
            return 1;
    }
    return 0;
}

static void base_name(const char *path, char *out, int size)
{
    const char *b = path, *p;
    char *dot;
    for (p = path; *p; p++)
        if (*p == '/' || *p == '\\')
            b = p + 1;
    snprintf(out, size, "%s", b);
    if ((dot = strrchr(out, '.')) != NULL)
        *dot = 0;
}

static int test_movie(const char *arg, const char *out_dir, FILE *res)
{
    char host[1100], name[256], path[1400];
    int w, h, W, H, ok = 1;
    uint32_t frames, n = 0;
    double ms;
    void *m;
    vsmooth *v;
    avi a;
    uint8_t *prev, *cur, *mid, *pic;
    const uint8_t *px, *pal;
    vsmooth_stats st;
    uint64_t t0, t1, write_ns = 0;

    if (!find_movie(arg, host, sizeof host)) {
        fprintf(res, "%s: not found (a name of the game's MOVIE folder, or a .smk file)\n", arg);
        return 0;
    }
    m = port_smk_open(host, &w, &h, &frames, &ms);
    if (!m) {
        fprintf(res, "%s: not a Smacker movie\n", host);
        return 0;
    }
    v = vsmooth_begin(w, h);
    if (!v) {
        port_smk_close(m);
        fprintf(res, "%s: smoothing is not ready\n", arg);
        return 0;
    }
    base_name(host, name, sizeof name);
    snprintf(path, sizeof path, "%s/%s-compare.avi", out_dir, name);
    W = w * 2 + 4;                      /* two pictures, a gap between */
    H = h;
    if (!avi_open(&a, path, W, H, (int)(1000.0 / ms * 2 + 0.5))) {
        vsmooth_end(v);
        port_smk_close(m);
        fprintf(res, "%s: cannot write %s\n", arg, path);
        return 0;
    }
    prev = malloc((size_t)w * h * 3);
    cur = malloc((size_t)w * h * 3);
    mid = malloc((size_t)w * h * 3);
    pic = calloc((size_t)W * H, 3);
    t0 = SDL_GetTicks();
    while (port_smk_next(m, &px, &pal)) {
        vsmooth_push(v, n, px, pal);
        vsmooth_rgb(v, n, cur);
        if (n > 0) {
            /* the in-between picture: the game shows the earlier picture meanwhile */
            int r = vsmooth_mid(v, n, mid, 20000);
            if (r == 0)
                ok = 0;
            put(pic, W, 0, prev, w, h);
            put(pic, W, w + 4, r == 1 ? mid : prev, w, h);
            t1 = SDL_GetTicksNS();
            avi_frame(&a, pic);
            write_ns += SDL_GetTicksNS() - t1;
        }
        put(pic, W, 0, cur, w, h);
        put(pic, W, w + 4, cur, w, h);
        t1 = SDL_GetTicksNS();
        avi_frame(&a, pic);
        write_ns += SDL_GetTicksNS() - t1;
        memcpy(prev, cur, (size_t)w * h * 3);
        n++;
    }
    avi_close(&a);
    vsmooth_get_stats(v, &st);
    vsmooth_end(v);
    port_smk_close(m);
    fprintf(res, "%-10s %3dx%-3d %5u pictures at %.0f fps: %5u in-between made, %.1f ms each "
            "(at most %.1f), %u scene cuts, %u skipped; %.1f s in all (%.1f s writing the AVI) -> %s\n",
            name, w, h, frames, 1000.0 / ms, st.made, st.made ? st.total_ms / st.made : 0.0,
            st.max_ms, st.cuts, st.dropped, (SDL_GetTicks() - t0) / 1000.0, write_ns / 1e9, path);
    fflush(res);
    free(prev);
    free(cur);
    free(mid);
    free(pic);
    return ok;
}

int vsmooth_test_main(int argc, char **argv)
{
    static const char *defaults[] = { "OPENERA", "SCEN05A", "SCEN20A", "BRIEF01A", "NIKDIE" };
    char out_dir[1100], res_path[1200];
    const char *base = SDL_GetBasePath();
    int gpu = -1, i, count = 0, ok = 1;
    const char *list[64];
    FILE *res;

    snprintf(out_dir, sizeof out_dir, "%sSmoothTest", base ? base : "");
    for (i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "--gpu") && i + 1 < argc) {
            i++;
            gpu = !SDL_strcasecmp(argv[i], "integrated") ? -2 : !SDL_strcasecmp(argv[i], "discrete") ? -3 : atoi(argv[i]);
        } else if (!SDL_strcasecmp(argv[i], "integrated") || !SDL_strcasecmp(argv[i], "discrete"))
            gpu = argv[i][0] == 'i' || argv[i][0] == 'I' ? -2 : -3;
        else if (!strcmp(argv[i], "--model") && i + 1 < argc)
            vsmooth_set_model(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc)
            snprintf(out_dir, sizeof out_dir, "%s", argv[++i]);
        else if (count < 64)
            list[count++] = argv[i];
    }
    if (!count)
        for (; count < (int)SDL_arraysize(defaults); count++)
            list[count] = defaults[count];
    SDL_CreateDirectory(out_dir);
    snprintf(res_path, sizeof res_path, "%s/results.txt", out_dir);
    res = fopen(res_path, "w");
    if (!res) {
        port_log("smooth test: cannot write %s\n", res_path);
        return 1;
    }
    fprintf(res, "Terra Nova: Freefall smoothing test (15 -> 30 pictures a second)\n");
    if (vsmooth_start(1, gpu) != 1) {
        fprintf(res, "Smoothing does not work here: %s\n%s", vsmooth_status(), vsmooth_cards());
        fclose(res);
        return 1;
    }
    fprintf(res, "Vulkan cards:\n%s", vsmooth_cards());
    fprintf(res, "%s\nIn the AVI files: left the movie as the game shows it, right smoothed.\n"
            "Real time needs each in-between picture in under 66 ms.\n\n", vsmooth_status());
    fflush(res);
    for (i = 0; i < count; i++)
        ok &= test_movie(list[i], out_dir, res);
    fclose(res);
    vsmooth_stop();
    port_log("smooth test: results in %s\n", res_path);
    return ok ? 0 : 1;
}
