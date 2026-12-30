/* Exercise the private capture and replay layout without opening a GPU device. */
#include "../port/video/gpuland.c"
#include <stdio.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d: %s\n", __LINE__, #expr); exit(1); \
} } while (0)

void port_log(const char *fmt, ...) { (void)fmt; }
void port_parallel(void (*fn)(void *, int, int), void *arg, int n)
{
    for (int i = 0; i < n; i++)
        fn(arg, i, 0);
}

static int sprite(uint8_t *rgba, int w, int h)
{
    return port_gl_fx(rgba, w, h, rgba, 0, 0, 8, 8, 0, 1, NULL);
}

int main(void)
{
    void *slot = NULL;
    Capture *packet = calloc(1, PORT_GL_PACKET);
    uint8_t canvas[64] = {0}, buffers[4][4096], rgba[FX_DIM * FX_DIM * 4] = {0};
    uint16_t tiles[64];
    PortGlVert v[4] = {{0,0,1,0,0,0}, {1,0,1,512,0,0}, {1,1,1,512,512,0}, {0,1,1,0,512,0}};
    PortGlObjVert obj[3] = {{0}};
    CHECK(packet);
    port_gl_replay_mode(3, packet);
    for (int run = 0; run < 2; run++) {
        port_gl_begin(&slot, canvas, 8, 8, 4, 4, 1);
        CHECK(port_gl_tile(64, NULL) == -1);
        /* The blast mapper cycles through four scratch buffers. */
        for (int i = 0; i < 128; i++) {
            uint8_t *tex = buffers[i % 4];
            memset(tex, i + run, 4096);
            CHECK(port_gl_tile(i, tex) == i);
            if (i >= 64) tiles[i - 64] = i | ((i % 4) << 8);
        }
        tiles[25] = 0xffff;
        for (int i = 0; i < 17; i++) port_gl_patch(v, 4, tiles, 8, NULL);
        CHECK(!port_gl_obj(obj, 3, buffers[0], 512, 512, 0, NULL, buffers[0]));
        CHECK(port_gl_obj(obj, 3, buffers[0], 64, 64, 0, NULL, buffers[0]));

        /* Repeated sprites would overflow a packet if sent individually. */
        rgba[0] = run;
        for (int i = 0; i < 140; i++) CHECK(sprite(rgba, FX_DIM, FX_DIM));
        rgba[0] = 42;
        CHECK(sprite(rgba, 2, 1));
        rgba[0] = 99;
        for (int i = 0; i < 3; i++) {
            port_gl_shc[i] = 0x100;
            port_gl_fxsh[i] = 0x100;
        }
        port_gl_cover(canvas + 1, 0);
        port_gl_cover(canvas + 2, 0x200);
        port_gl_end();
        CHECK(port_gl_send(slot, packet));
        Capture *c = port_gl_receive(packet, 8, 8);
        CHECK(c && c->ntex == 128 && c->ntiles == 1088 && c->nv == 102 && c->onv == 3);
        for (int i = 0; i < 128; i++) CHECK(c->tex[i][1023] == i + run);
        for (int i = 0; i < 17; i++) {
            CHECK(!memcmp(c->tiles + i * 64, tiles, sizeof tiles));
            CHECK(c->v[i * 6].b[2] == TEX_MAX + i * 64 * 4 + 3);
        }
        CHECK(c->opool[4095] == 124 + run);
        CHECK(c->mask[0] == 0x500 && c->mask[1] == 0 && c->mask[2] == 0x200);
        CHECK(c->nimages == 2 && c->fpixels[0] == run && c->fpixels[c->images[1].offset] == 42);
        fx_prepare(c);
        CHECK(fx_nnew == (run ? 1 : 2));
        fx_prepare(c);
        CHECK(fx_nnew == 0);
        packet->fx[0].image = 2;
        CHECK(!port_gl_receive(packet, 8, 8));
        packet->fx[0].image = 0;
        packet->images[0].offset = packet->fpixels_used;
        CHECK(!port_gl_receive(packet, 8, 8));
    }
    port_gl_begin(&slot, canvas, 8, 8, 4, 4, 1);
    for (int i = 0; i < FX_MAX; i++) {
        rgba[0] = i;
        CHECK(sprite(rgba, 1, 1));
    }
    CHECK(sprite(rgba, 1, 1));
    rgba[0] = FX_MAX;
    CHECK(!sprite(rgba, 1, 1));
    port_gl_end();
    fx_prepare(slot);
    CHECK(fx_nnew == FX_MAX);
    puts("GPU terrain, objects, effects and replay capture passed");
    return 0;
}
