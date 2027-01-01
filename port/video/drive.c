/* Mission and legacy drive views share the same textured model. */
#include "g5_b.h"
#include "gpuland.h"
#include "fxpack.h"
#include "platform.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>
#include "drive.h"
#include "diegocar.h"

extern long map_2949C4(long x,long y);
extern unsigned char *stbi_load_from_memory(const unsigned char *,int,int *,int *,int *,int);
extern void stbi_image_free(void *);
extern const unsigned char diego0[],diego1[],diego2[],diego3[];
extern const unsigned diego0_len,diego1_len,diego2_len,diego3_len;

#define METRES 6.f
#define EDGE (512*METRES)
#define TAU 6.28318530718f
#define GRID RP_DRIVE_GRID
#define DRIVE_ZOOM 1.17f
static _Thread_local struct {
    int brake;
    float orbit, elevation, distance;
    DiegoCar car;
    CarVec floor[GRID+1][GRID+1];
    CarVec contact[4];
} drive;

static void drive_orbit(float dx,float dy,float wheel);

static CarVec load_vec(const float v[3]) { return (CarVec){v[0],v[1],v[2]}; }

/* Camera target is local to the drive viewer: 0 recorded, 1 chase,
 * 2 orbit. Free flight starts from the current view. */
void drive_camera_mode(ReplayCamera *cam,int mode)
{
    cam->mode=mode==RP_FLY ? RP_FLY : RP_ORBIT;
    cam->target=mode==RP_CHASE ? 1 : mode==RP_ORBIT ? 2 : 0;
    cam->zoom=DRIVE_ZOOM;
    cam->roll=0;
    cam->speed=1;
    drive.orbit=0;
    drive.elevation=.34f;
    drive.distance=8.4f*CAR_OLD_SCALE;
}

void drive_play_orbit(ReplayCamera *cam,float dx,float dy,float zoom)
{
    if (!dx && !dy && !zoom) return;
    if (cam->target!=2) {
        drive.orbit=cam->yaw;
        drive.elevation=cam->pitch;
        cam->target=2;
    }
    drive_orbit(dx,dy,zoom);
}

void drive_play(const DriveSample *s,ReplayCamera *cam)
{
    DiegoCar *c=&drive.car;
    c->scale=CAR_OLD_SCALE;
    c->pos=load_vec(s->position);
    c->front=load_vec(s->front);
    c->right=load_vec(s->right);
    c->up=load_vec(s->up);
    c->time=s->time;
    c->boosting=0;
    drive.brake=s->braking;
    for (int i=0;i<4;i++) {
        CarWheel *w=&c->wheel[i];
        w->travel=s->travel[i];
        w->spin=s->spin[i];
        w->steer=s->steer[i];
        w->center=car_point(c,(i<2?.5f:-.5f)*CAR_BASE,(i&1?.5f:-.5f)*CAR_TRACK,w->travel-.55f);
        drive.contact[i]=w->center;
        drive.contact[i].z=s->contact[i];
    }
    for (int i=0;i<=GRID;i++) for (int j=0;j<=GRID;j++) {
        CarVec p=car_point(c,(i-GRID/2)*.71f,(j-GRID/2)*.405f,0);
        p.z=s->floor[i][j];
        drive.floor[i][j]=p;
    }
    cam->zoom=DRIVE_ZOOM;
    cam->roll=0;
    if (cam->mode==RP_FLY) return;
    if (!cam->target) {
        cam->x=s->eye[0]; cam->y=s->eye[1]; cam->z=s->eye[2];
        cam->yaw=s->yaw; cam->pitch=s->pitch;
        return;
    }
    cam->yaw=cam->target==1 ? s->follow : drive.orbit;
    cam->pitch=drive.elevation;
    float d=drive.distance*cosf(cam->pitch);
    cam->x=(c->pos.x-d*cosf(cam->yaw))/METRES;
    cam->y=(c->pos.y-d*sinf(cam->yaw))/METRES;
    cam->z=(c->pos.z+.68f*CAR_OLD_SCALE+drive.distance*sinf(cam->pitch))/METRES;
}

static void drive_orbit(float dx,float dy,float wheel)
{
    drive.orbit=remainderf(drive.orbit+dx*4,TAU);
    drive.elevation=SDL_clamp(drive.elevation+dy*2,.1f,1.05f);
    drive.distance=SDL_clamp(drive.distance*expf(-wheel*.12f),5.6f*CAR_OLD_SCALE,16.f*CAR_OLD_SCALE);
}

static float terrain(float x,float y)
{
    const float k=65536.f/METRES;
    return map_2949C4((long)(SDL_clamp(x,.1f,EDGE-.1f)*k),
                       (long)(SDL_clamp(y,.1f,EDGE-.1f)*k))/k;
}

static void contacts(const DiegoCar *c)
{
    for (int i=0;i<4;i++) {
        CarVec p=c->wheel[i].center;
        p.z=terrain(p.x,p.y);
        drive.contact[i]=p;
    }
    for (int i=0;i<=GRID;i++) for (int j=0;j<=GRID;j++) {
        CarVec p=car_point(c,(i-GRID/2)*.71f,(j-GRID/2)*.405f,0);
        p.z=terrain(p.x,p.y)+.01f;
        drive.floor[i][j]=p;
    }
}

/* A small depth-buffered model pass shared by GPU and software photo
 * views. The texture stays at its native resolution even on a close-up. */
#define WIDTH 1280
#define HEIGHT 720
enum { PAINT, SHADE, GLASS, RUBBER, TRIM, BRAKE, LAMP, AMBER, FLAME, CORE, MATERIALS };
typedef struct { float x,y,q,u,v; } Vertex;
static _Thread_local struct {
    SDL_Texture *layer;
    float *depth;
    uint32_t *pixels;
    int stride;
    uint32_t ink[4][MATERIALS][1024];
    int frame;
    CarVec eye,forward,right,up;
    float focal,fy;
    int width,height;
    int shadow_left,shadow_top,shadow_right,shadow_bottom;
    uint32_t *surface;
    size_t capacity;
    const uint8_t *map;
    uint32_t map_rgb[256];
} model;

/* The live tactical display uses the mission palette directly. It is
 * emissive, so cabin shadow and the Diego wrap do not tint the map. */
void drive_dashboard(const uint8_t *map)
{
    model.map=map;
    if (!map) return;
    int shift=port_video.dac_bits==8 ? 0 : 2;
    for (int i=0;i<256;i++) {
        const uint8_t *p=port_video.dac+3*i;
        model.map_rgb[i]=0xff000000u | (p[0]<<(16+shift)) | (p[1]<<(8+shift)) | (p[2]<<shift);
    }
}

void drive_release(void)
{
    if (model.layer) SDL_DestroyTexture(model.layer);
    model.layer=NULL;
    SDL_free(model.surface);
    model.surface=NULL;
    SDL_free(model.depth);
    model.depth=NULL;
    model.capacity=0;
}

static int load_wrap(SDL_Renderer *renderer)
{
    const unsigned char *png[]={diego0,diego1,diego2,diego3};
    unsigned lengths[]={diego0_len,diego1_len,diego2_len,diego3_len};
    /* Darken glass, running gear and recessed panels without dropping the wrap. */
    const unsigned shade[]={255,175,95,68,143,46,55,80,72,55};
    const unsigned glow[]={0x080400,0x070605,0x06141e,0x06070a,0x100904,0xce1007,0xc8c7a0,0xaf5200,0xff5400,0xffeb86};
    for (int f=0;f<4;f++) {
        int w,h,n;
        unsigned char *src=stbi_load_from_memory(png[f],lengths[f],&w,&h,&n,4);
        if (!src || w!=32 || h!=32) {
            stbi_image_free(src);
            return 0;
        }
        for (int m=0;m<MATERIALS;m++) for (int i=0;i<1024;i++) {
            unsigned rgb=0xff000000;
            for (int j=0;j<3;j++) {
                int shift=(2-j)*8;
                unsigned v=src[4*i+j]*shade[m]/255+((glow[m]>>shift)&255);
                rgb|=SDL_min(255u,v)<<shift;
            }
            model.ink[f][m][i]=rgb;
        }
        stbi_image_free(src);
    }
    if (!renderer) return 1;
    model.depth=SDL_malloc(WIDTH*HEIGHT*sizeof(float));
    model.layer=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,WIDTH,HEIGHT);
    if (!model.layer || !model.depth) { drive_release(); return 0; }
    SDL_SetTextureBlendMode(model.layer,SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(model.layer,SDL_SCALEMODE_LINEAR);
    return 1;
}

static Vertex project(CarVec p,float u,float v)
{
    CarVec d=cv_sub(p,model.eye);
    float z=cv_dot(d,model.forward);
    if (z<.15f) return (Vertex){0};
    float q=1/z;
    return (Vertex){model.width*.5f+cv_dot(d,model.right)*model.focal*q,
                    model.height*.5f-cv_dot(d,model.up)*model.fy*q,q,32*u*q,32*v*q};
}

/* Negative materials are the shadow grid, with opacity in u. */
static void tri(Vertex a,Vertex b,Vertex c,int mat)
{
    if (!a.q || !b.q || !c.q) return;
    float bx=b.x-a.x,by=b.y-a.y,cx=c.x-a.x,cy=c.y-a.y;
    float det=bx*cy-by*cx;
    if (fabsf(det)<.01f) return;
    int x0=SDL_max(0,(int)fminf(a.x,fminf(b.x,c.x)));
    int y0=SDL_max(0,(int)fminf(a.y,fminf(b.y,c.y)));
    int x1=SDL_min(model.width-1,(int)fmaxf(a.x,fmaxf(b.x,c.x)));
    int y1=SDL_min(model.height-1,(int)fmaxf(a.y,fmaxf(b.y,c.y)));
    if (x0>x1 || y0>y1) return;
    if (mat<0) {
        model.shadow_left=SDL_min(model.shadow_left,x0);
        model.shadow_top=SDL_min(model.shadow_top,y0);
        model.shadow_right=SDL_max(model.shadow_right,x1+1);
        model.shadow_bottom=SDL_max(model.shadow_bottom,y1+1);
    }
    float ds=cy/det,dt=-by/det;
    for (int y=y0;y<=y1;y++) {
        float s=(x0+.5f-a.x)*ds-(y+.5f-a.y)*cx/det;
        float t=(x0+.5f-a.x)*dt+(y+.5f-a.y)*bx/det;
        float *depth=model.depth+y*model.width;
        uint32_t *row=model.pixels+y*model.stride;
        for (int x=x0;x<=x1;x++,s+=ds,t+=dt) {
            float r=1-s-t;
            if (s<-.0001f || t<-.0001f || r<-.0001f) continue;
            float q=r*a.q+s*b.q+t*c.q;
            if (depth[x]>=q) continue;
            float u=(r*a.u+s*b.u+t*c.u)/q;
            if (mat<0) {
                uint32_t opacity=(uint32_t)SDL_clamp(u*7,0.f,224.f)<<24;
                if (opacity>row[x]) row[x]=opacity|0x06060a;
                continue;
            }
            float v=(r*a.v+s*b.v+t*c.v)/q;
            depth[x]=q;
            if (mat==MATERIALS) {
                int mx=SDL_clamp((int)(u*DRIVE_MAP_W/32),0,DRIVE_MAP_W-1);
                int my=SDL_clamp((int)(v*DRIVE_MAP_H/32),0,DRIVE_MAP_H-1);
                row[x]=model.map_rgb[model.map[my*DRIVE_MAP_W+mx]];
            } else row[x]=model.ink[model.frame][mat][SDL_clamp((int)v,0,31)*32+SDL_clamp((int)u,0,31)];
        }
    }
}

static void panel(CarVec a,CarVec b,CarVec c,CarVec d,int mat)
{
    Vertex p=project(a,0,0),q=project(b,1,0),r=project(c,1,1),s=project(d,0,1);
    if (!p.q || !q.q || !r.q || !s.q) {
        /* Side windows straddle the eye plane while the driver turns.
         * Clip before projection so the rest of the door stays visible. */
        if (!p.q && !q.q && !r.q && !s.q) return;
        CarVec corners[]={a,b,c,d};
        const float u[]={0,1,1,0}, v[]={0,0,1,1};
        Vertex clipped[8];
        int count=0;
        for (int i=0,j=3;i<4;j=i++) {
            float z0=cv_dot(cv_sub(corners[j],model.eye),model.forward);
            float z1=cv_dot(cv_sub(corners[i],model.eye),model.forward);
            if ((z0<.151f)!=(z1<.151f)) {
                float t=(.151f-z0)/(z1-z0);
                CarVec point=cv_add(corners[j],cv_mul(cv_sub(corners[i],corners[j]),t));
                clipped[count++]=project(point,u[j]+t*(u[i]-u[j]),v[j]+t*(v[i]-v[j]));
            }
            if (z1>=.151f) clipped[count++]=project(corners[i],u[i],v[i]);
        }
        for (int i=2;i<count;i++) tri(clipped[0],clipped[i-1],clipped[i],mat);
        return;
    }
    tri(p,q,r,mat);
    tri(p,r,s,mat);
}

static void begin_shadows(void)
{
    model.shadow_left=model.width;
    model.shadow_top=model.height;
    model.shadow_right=model.shadow_bottom=0;
}

static void shadow(int live_ground)
{
    Vertex grid[GRID+1][GRID+1];
    float gap=drive.car.pos.z-drive.floor[GRID/2][GRID/2].z;
    float strength=SDL_clamp(1.1f-.49f*gap/drive.car.scale,0.f,.72f);
    for (int i=0;i<=GRID;i++) for (int j=0;j<=GRID;j++) {
        float dx=2.f*i/GRID-1,dy=2.f*j/GRID-1;
        float falloff=SDL_max(0.f,1-dx*dx-dy*dy);
        float a=strength*falloff*falloff*(3-2*falloff);
        grid[i][j]=project(drive.floor[i][j],a,0);
        if (i && j) {
            tri(grid[i-1][j-1],grid[i][j-1],grid[i][j],-1);
            tri(grid[i-1][j-1],grid[i][j],grid[i-1][j],-1);
        }
    }
    /* A separate short contact patch fades out when a wheel lifts. */
    for (int i=0;i<4;i++) {
        CarVec p=drive.contact[i];
        float air=(drive.car.wheel[i].center.z-p.z-car_radius(&drive.car))/drive.car.scale;
        if (air>.15f) continue;
        Vertex mid=project(p,.98f*(1-SDL_clamp(air/.15f,0.f,1.f)),0);
        Vertex prev={0};
        for (int j=0;j<=12;j++) {
            float a=j*TAU/12;
            CarVec edge=cv_add(p,cv_add(cv_mul(drive.car.front,.49f*drive.car.scale*cosf(a)),
                                       cv_mul(drive.car.right,.36f*drive.car.scale*sinf(a))));
            /* Old drive tapes only store the height at the wheel centre. */
            edge.z=live_ground ? terrain(edge.x,edge.y) : p.z;
            Vertex next=project(edge,0,0);
            if (j) tri(mid,prev,next,-1);
            prev=next;
        }
    }
}

static CarVec body(float x,float y,float z) { return car_point(&drive.car,x,y,z); }

/* Trapezoidal sections, indexed clockwise from the rear left. */
typedef struct { float rear,nose,width,z; } Section;
static void shell(Section low,Section high,int top,int sides,int ends)
{
    CarVec a[4],b[4];
    for (int j=0;j<4;j++) {
        float sign=j<2 ? -1.f : 1.f;
        a[j]=body(j==1||j==2 ? low.nose : low.rear,sign*low.width,low.z);
        b[j]=body(j==1||j==2 ? high.nose : high.rear,sign*high.width,high.z);
    }
    for (int j=0;j<4;j++) {
        int next=(j+1)%4;
        panel(b[next],b[j],a[j],a[next],j&1 ? ends : sides);
    }
    panel(b[1],b[2],b[3],b[0],top);
    panel(a[0],a[3],a[2],a[1],RUBBER);
}

static void box(float x,float y,float z,float l,float w,float h,int material)
{
    CarVec p[8];
    for (int i=0;i<8;i++)
        p[i]=body(x+(i&1?l:-l)*.5f,y+(i&2?w:-w)*.5f,z+(i&4?h:-h)*.5f);
    panel(p[5],p[7],p[6],p[4],material);
    panel(p[0],p[2],p[3],p[1],RUBBER);
    panel(p[4],p[6],p[2],p[0],material);
    panel(p[7],p[5],p[1],p[3],material);
    panel(p[5],p[4],p[0],p[1],material);
    panel(p[6],p[7],p[3],p[2],material);
}

static void exhaust(int side)
{
    float y=.58f*side;
    box(-2.29f,y,-.24f,.34f,.36f,.25f,TRIM);
    box(-2.46f,y,-.24f,.04f,.29f,.19f,RUBBER);
    if (!drive.car.boosting) return;
    float len=1.65f+.27f*sinf(drive.car.time*48+side);
    for (int i=0;i<8;i++) {
        float a=i*TAU/8,b=(i+1)*TAU/8;
        CarVec p=body(-2.49f,y+.14f*cosf(a),-.24f+.094f*sinf(a));
        CarVec q=body(-2.49f,y+.14f*cosf(b),-.24f+.094f*sinf(b));
        CarVec r=body(-2.88f,y+.21f*cosf(b),-.24f+.16f*sinf(b));
        CarVec s=body(-2.88f,y+.21f*cosf(a),-.24f+.16f*sinf(a));
        CarVec tip=body(-2.49f-len,y,-.2f);
        panel(p,q,r,s,CORE);
        panel(s,r,tip,tip,FLAME);
    }
}

static void coachwork(void)
{
    /* Short overhangs, flared fenders, a sloping windshield and a high tail. */
    shell((Section){-2.09f,2.08f,.78f,-.33f},(Section){-2.22f,2.25f,.91f,.13f},TRIM,SHADE,TRIM);
    shell((Section){-2.22f,2.25f,.94f,.13f},(Section){-2.12f,2.12f,.89f,.36f},PAINT,PAINT,PAINT);
    shell((Section){-1.74f,1.14f,.87f,.36f},(Section){-1.07f,.48f,.72f,.91f},PAINT,GLASS,GLASS);
    box(-.30f,0,.934f,1.64f,1.50f,.075f,PAINT);
    box(-2.2f,0,-.19f,.18f,1.89f,.14f,RUBBER);
    box(2.21f,0,-.19f,.16f,1.88f,.14f,RUBBER);
    box(-2.24f,0,.07f,.08f,.68f,.46f,PAINT);
    box(2.23f,0,.04f,.10f,.92f,.22f,RUBBER);
    box(-1.97f,0,.683f,.32f,2.09f,.075f,PAINT);
    for (int s=-1;s<=1;s+=2) {
        box(-1.95f,.67f*s,.5f,.11f,.065f,.31f,TRIM);
        box(-2.21f,.68f*s,.195f,.09f,.41f,drive.brake ? .208f : .132f,BRAKE);
        box(2.215f,.70f*s,.20f,.12f,.35f,.15f,LAMP);
        exhaust(s);
        box(.02f,.94f*s,-.22f,1.62f,.135f,.13f,TRIM);
        box(.02f,.933f*s,.035f,1.68f,.09f,.43f,PAINT);
        box(.78f,.99f*s,.54f,.17f,.23f,.14f,TRIM);
        panel(body(-.55f,.74f*s,.92f),body(-.45f,.74f*s,.92f),
              body(-.45f,.89f*s,.35f),body(-.55f,.89f*s,.35f),SHADE);
        for (int j=-1;j<=1;j+=2) {
            box(j*1.44f,s*.995f,.263f,1.26f,.39f,.14f,SHADE);
            /* Coil and lower wishbone move with this corner's strut. */
            const CarWheel *w=&drive.car.wheel[(j<0?2:0)+(s>0)];
            float z=w->travel-.55f;
            box(j*1.44f,s*.75f,z,.18f,.52f,.10f,TRIM);
            box(j*1.44f,s*.75f,z*.5f,.09f,.09f,-z,SHADE);
            for (int k=1;k<6;k++)
                box(j*1.44f,s*.75f,z*k/6,.155f,.155f,.025f,AMBER);
        }
    }
}


static void wheel(int i)
{
    const DiegoCar *c=&drive.car;
    const CarWheel *w=&c->wheel[i];
    int sign=i&1 ? 1 : -1;
    float cs=cosf(w->steer),sn=sinf(w->steer);
    CarVec across=cv_add(cv_mul(c->right,cs),cv_mul(c->front,-sn));
    CarVec along=cv_add(cv_mul(c->front,cs),cv_mul(c->right,sn));
    CarVec half=cv_mul(across,.202f*c->scale*sign);
    CarVec outer=cv_add(w->center,half),inner=cv_sub(w->center,half);
    for (int j=0;j<8;j++) {
        float a=j*(TAU/8), b=(j+1)*(TAU/8);
        CarVec v=cv_add(cv_mul(along,cosf(a-w->spin)),cv_mul(c->up,sinf(a-w->spin)));
        CarVec u=cv_add(cv_mul(along,cosf(b-w->spin)),cv_mul(c->up,sinf(b-w->spin)));
        CarVec p=cv_add(outer,cv_mul(v,car_radius(c))), q=cv_add(outer,cv_mul(u,car_radius(c)));
        CarVec r=cv_add(inner,cv_mul(u,car_radius(c))), s=cv_add(inner,cv_mul(v,car_radius(c)));
        panel(p,q,r,s,j&1 ? RUBBER : GLASS);
        tri(project(outer,.5f,.5f),project(p,0,1),project(q,1,1),RUBBER);
        tri(project(inner,.5f,.5f),project(s,0,1),project(r,1,1),RUBBER);
        /* Individual, raised rectangular tread blocks. */
        CarVec lift=cv_mul(cv_add(v,u),.022f), inset=cv_mul(cv_sub(q,p),.09f);
        CarVec l=cv_add(p,inset),m=cv_sub(q,inset),n=cv_sub(r,inset),o=cv_add(s,inset);
        panel(cv_add(l,lift),cv_add(m,lift),cv_add(n,lift),cv_add(o,lift),j&1 ? TRIM : SHADE);
        panel(cv_add(l,lift),cv_add(m,lift),m,l,RUBBER);
        panel(cv_add(l,lift),cv_add(o,lift),o,l,RUBBER);
        panel(cv_add(n,lift),cv_add(m,lift),m,n,RUBBER);
        CarVec hub=cv_add(outer,cv_mul(half,.07f));
        tri(project(hub,.5f,.5f),
            project(cv_add(hub,cv_mul(v,.324f*c->scale)),.5f+.5f*cosf(a),.5f-.5f*sinf(a)),
            project(cv_add(hub,cv_mul(u,.324f*c->scale)),.5f+.5f*cosf(b),.5f-.5f*sinf(b)),PAINT);
    }
}

void drive_draw(SDL_Renderer *renderer,const SDL_FRect *dst,const ReplayImage *image)
{
    if (!model.layer && !load_wrap(renderer)) return;
    int pitch;
    void *pixels;
    if (!SDL_LockTexture(model.layer,NULL,&pixels,&pitch)) return;
    model.stride=pitch/4;
    model.pixels=pixels;
    memset(pixels,0,pitch*HEIGHT);
    memset(model.depth,0,WIDTH*HEIGHT*sizeof(float));
    const ReplayEye *e=&image->eye;
    float yaw=e->yaw*(TAU/65536),pitch_angle=e->pitch*(TAU/65536);
    float ch=cosf(yaw),sh=sinf(yaw),cp=cosf(pitch_angle),sp=sinf(pitch_angle);
    model.eye=cv_mul((CarVec){e->x,e->y,e->z},METRES/65536);
    model.forward=(CarVec){cp*ch,cp*sh,-sp};
    model.right=(CarVec){-sh,ch,0};
    model.up=cv_cross(model.forward,model.right);
    model.width=WIDTH; model.height=HEIGHT;
    model.fy=model.focal=WIDTH*.5f*DRIVE_ZOOM*1.1f;
    model.frame=(int)(drive.car.time*8)%4;
    begin_shadows();
    shadow(0);
    coachwork();
    for (int i=0;i<4;i++) wheel(i);
    SDL_UnlockTexture(model.layer);
    SDL_RenderTexture(renderer,model.layer,NULL,dst);
}


/* Keep both cameras on the gun sight, independent of suit head bob. */
float drive_set_view(void *view,int mode,unsigned short heading,unsigned short tilt)
{
    FfView *v=view;
    const DiegoCar *c=&drive_pose()->car;
    v->heading=heading;
    v->pitch=tilt;
    float yaw=v->heading*(TAU/65536), look=(short)v->pitch*(TAU/65536);
    float zoom=1.02f, pitch;
    CarVec seat=drive_eye(c),eye;
    if (mode==DRIVE_CAB) {
        eye=seat;
        pitch=look;
        zoom=.89f;
    } else if (mode==DRIVE_HOOD) {
        eye=car_point(c,1.15f,0,.74f);
        pitch=look;
        zoom=1.f;
    } else {
        /* Lift the chase boom over crests without pitching the car's
         * suspension into the horizon. Leave lead room above the roof. */
        int track=mode==DRIVE_TRACK;
        if (track) seat=c->pos;
        float dist=14.f*cosf(look), height=(track ? 5.4f : 4.12f)+14.f*sinf(look);
        float dx=-cosf(yaw)*dist, dy=-sinf(yaw)*dist;
        for (int i=1;i<=12;i++) {
            float t=i/12.f;
            float z=terrain(seat.x+dx*t,seat.y+dy*t);
            height=fmaxf(height,(z+.7f-c->pos.z)/t);
        }
        eye=(CarVec){seat.x+dx,seat.y+dy,c->pos.z+height};
        /* Replay chase frames the chassis. The live sight instead
         * converges with the gun line at 40 m. */
        pitch=track ? atan2f(height,dist)-.11f :
                     atan2f(eye.z-seat.z+40*sinf(look),dist+40*cosf(look));
    }
    eye.x=SDL_clamp(eye.x,.1f,EDGE-.1f);
    eye.y=SDL_clamp(eye.y,.1f,EDGE-.1f);
    pitch=SDL_clamp(pitch,-1.32f,1.32f);
    v->x=(long)(eye.x*(65536/METRES));
    v->y=(long)(eye.y*(65536/METRES));
    v->z=(long)(eye.z*(65536/METRES));
    v->pitch=(unsigned short)(int)(pitch*(65536/TAU));
    v->bank=0;
    return zoom;
}

/* The dashboard, cowl, pillars and wheel are in car space so the driver
 * can look away from the windshield while firing. */
static void interior(void)
{
    panel(body(1.08f,-.89f,.36f),body(2.12f,-.89f,.36f),
          body(2.12f,.89f,.36f),body(1.08f,.89f,.36f),PAINT);
    box(.74f,0,.355f,.74f,1.8f,.17f,RUBBER);
    box(.63f,0,.439f,.32f,1.75f,.038f,TRIM);
    box(.84f,0,-.09f,.12f,1.8f,.82f,RUBBER);
    /* Close the cabin right back to the rear glass. Leave the centre
     * of the rear window clear between the two headrests. */
    box(-.34f,0,1.095f,1.72f,1.68f,.06f,RUBBER);
    box(-.38f,0,-.43f,2.78f,1.84f,.08f,RUBBER);
    box(-1.58f,0,-.03f,.12f,1.84f,.8f,RUBBER);
    box(-1.77f,0,.36f,.70f,1.78f,.075f,PAINT);
    box(-1.28f,0,.08f,.18f,1.56f,.72f,SHADE);
    box(-.94f,0,-.14f,.55f,1.59f,.16f,RUBBER);
    box(-.02f,0,-.06f,1.08f,.16f,.38f,TRIM);
    box(-1.97f,0,.683f,.32f,2.09f,.075f,PAINT);
    box(-1.10f,0,1.02f,.16f,1.56f,.1f,TRIM);
    for (int s=-1;s<=1;s+=2) {
        panel(body(.34f,.68f*s,1.075f),body(.34f,.79f*s,1.075f),
              body(1.14f,.92f*s,.35f),body(1.14f,.82f*s,.35f),TRIM);
        box(-.24f,.88f*s,-.065f,2.73f,.13f,.84f,RUBBER);
        box(-1.95f,.67f*s,.5f,.11f,.065f,.31f,TRIM);
        panel(body(-1.08f,.70f*s,1.05f),body(-1.20f,.81f*s,1.05f),
              body(-1.70f,.9f*s,.36f),body(-1.52f,.78f*s,.36f),SHADE);
        box(-.51f,.81f*s,.68f,.095f,.085f,.76f,TRIM);
        box(-1.14f,.43f*s,.27f,.14f,.62f,.54f,RUBBER);
        box(-1.12f,.43f*s,.38f,.15f,.48f,.30f,SHADE);
        box(-1.15f,.43f*s,.575f,.05f,.20f,.09f,TRIM);
        box(-1.16f,.43f*s,.665f,.15f,.32f,.15f,SHADE);
        box(-.29f,.42f*s,-.12f,.67f,.61f,.21f,RUBBER);
        box(-.59f,.42f*s,.21f,.14f,.60f,.56f,RUBBER);
        box(-.55f,.42f*s,.24f,.09f,.46f,.38f,SHADE);
        if (s>0) box(-.59f,.42f,.63f,.14f,.33f,.21f,SHADE);
        box(-.18f,.88f*s,.325f,2.58f,.14f,.1f,SHADE);
        box(-.36f,.76f*s,1.035f,1.54f,.12f,.085f,TRIM);
        box(-1.06f,.79f*s,.69f,.15f,.15f,.74f,SHADE);
        box(-.37f,.794f*s,.18f,.52f,.07f,.064f,TRIM);
        box(.76f,.84f*s,.485f,.08f,.27f,.047f,RUBBER);
        box(.75f,.99f*s,.54f,.17f,.23f,.14f,TRIM);
    }
    box(.34f,0,1.035f,.16f,1.52f,.085f,RUBBER);
    box(.59f,.065f,.518f,.067f,.253f,.204f,RUBBER);
    if (model.map)
        panel(body(.554f,-.05f,.608f),body(.554f,.18f,.608f),
              body(.554f,.18f,.428f),body(.554f,-.05f,.428f),MATERIALS);
    /* +steer turns right. The rim is parameterized in right/up, so
     * clockwise as seen from the driver's seat is a negative angle. */
    float turn=-drive.car.steer*3;
    for (int i=0;i<24;i++) {
        float a=TAU*i/24+turn,b=TAU*(i+1)/24+turn;
        float inner=i%8==0 ? 0.f : .175f;
        panel(body(.395f,-.32f+.202f*cosf(a),.409f+.202f*sinf(a)),
              body(.395f,-.32f+.202f*cosf(b),.409f+.202f*sinf(b)),
              body(.395f,-.32f+inner*cosf(b),.409f+inner*sinf(b)),
              body(.395f,-.32f+inner*cosf(a),.409f+inner*sinf(a)),
              i==5 || i==6 ? AMBER : RUBBER);
    }
    box(.395f,-.32f,.409f,.05f,.13f,.11f,TRIM);
}

/* Blend the shadow over the card's actual terrain. Copy only the projected
 * footprint, before the solid body overwrites the opacity in the model. */
static int shadow_effect(int step)
{
    enum { LIMIT=256 }; /* maximum effect texture dimension */
    static _Thread_local uint8_t rgba[LIMIT*LIMIT*4];
    int left=model.shadow_left, top=model.shadow_top;
    int w=model.shadow_right-left, h=model.shadow_bottom-top;
    if (w<=0 || h<=0) return 0;
    int tw=SDL_min(w,LIMIT), th=SDL_min(h,LIMIT);
    uint8_t *dst=rgba;
    for (int y=0;y<th;y++) {
        int sy=top+(2*y+1)*h/(2*th);
        const uint32_t *row=model.pixels+sy*model.stride+left;
        for (int x=0;x<tw;x++) {
            *dst++=6;
            *dst++=6;
            *dst++=10;
            *dst++=row[(2*x+1)*w/(2*tw)]>>24;
        }
    }
    return port_gl_fx(rgba,tw,th,rgba,left*step,top*step,model.shadow_right*step,
                      model.shadow_bottom*step,0,1.f,NULL);
}

static uint32_t shade_ground(unsigned alpha,uint8_t index,uint32_t color)
{
    if (!color) {
        grs_rgb p=grd_bpal[index];
        color=(((p>>2)&255)<<16) | (((p>>13)&255)<<8) | ((p>>24)&255);
    }
    unsigned light=255-alpha;
    unsigned r=(((color>>16)&255)*light+6*alpha+127)/255;
    unsigned g=(((color>>8)&255)*light+6*alpha+127)/255;
    unsigned b=((color&255)*light+10*alpha+127)/255;
    return 0xff000000u | (r<<16) | (g<<8) | b;
}

static uint8_t palette_ink(uint32_t rgb)
{
    return grd_ipal[((rgb>>19)&31)|((rgb>>6)&992)|((rgb<<7)&31744)];
}

/* The mission canvas is indexed. Keep the sharp colour and GPU coverage
 * planes in sync when the car covers a piece of the background. */
static void draw_cars(const void *view,const void *camera,uint32_t *tc,const uint8_t *rows,int auxiliary)
{
    const DrivePose *own=drive_owned_pose(), *cabin=NULL, *cars[MATCH_CARS+1];
    int n=drive_match_poses(cars);
    /* A passenger can leave a parked vehicle behind. Only the car of
     * the live or recorded pilot's assigned seat can supply the cabin. */
    int rider=drive_match_driver(port_pba_replay_player>=0 ? port_pba_replay_player : game_player_entity);
    const DrivePose *seat=rider>0 && rider<=n ? cars[rider-1] : own;
    if (own) cars[n++]=own;
    if (!n || !grd_ipal) return;
    const FfView *v=view;
    const FfCamera *cam=camera;
    const grs_bitmap *bm=&cam->canvas->bm;
    if (!bm->bits || bm->w<=0 || bm->h<=0 || bm->row<bm->w) return;
    model.eye=cv_mul((CarVec){v->x,v->y,v->z},METRES/65536);
    float yaw=v->heading*(TAU/65536), pitch=v->pitch*(TAU/65536);
    float ch=cosf(yaw),sh=sinf(yaw),cp=cosf(pitch),sp=sinf(pitch);
    model.forward=(CarVec){cp*ch,cp*sh,-sp};
    model.right=(CarVec){-sh,ch,0};
    model.up=cv_cross(model.forward,model.right);
    if (v->bank) {
        float roll=v->bank*(TAU/65536);
        model.right=cv_sub(cv_mul(model.right,cosf(roll)),cv_mul(model.up,sinf(roll)));
        model.up=cv_cross(model.forward,model.right);
    }
    /* Keep the entire body and boost plume in the frustum test. Occupied
     * remote cars replace pilots even at the extended unit range. */
    float fx=cam->zx*(1.1f/65536), fy=cam->zy*(1.1f/65536);
    int visible=0;
    for (int i=0;i<n;i++) {
        const DrivePose *pose=cars[i];
        CarVec d=cv_sub(pose->car.pos,model.eye);
        float distance=cv_dot(d,d), z=cv_dot(d,model.forward);
        float range=pose!=own && pose->seated ? 96*METRES : 180.f;
        float radius=pose->car.boosting ? 8.f : 5.f;
        if (distance>range*range || z < -radius ||
            (fabsf(cv_dot(d,model.right))-radius)*fx>(z+radius)*bm->w*.5f ||
            (fabsf(cv_dot(d,model.up))-radius)*fy>(z+radius)*bm->h*.5f) continue;
        /* The native squad panel temporarily restores the helmet camera
         * inside the driver's suit. Never put a bystander in another cab. */
        int inside=pose==seat && pose->seated && distance<(rider ? 6.25f : 5.f);
        if (inside && (auxiliary || (drive_view()==DRIVE_FOOT && !demo_reading && port_pba_replay_player<0))) continue;
        int steps=SDL_max(12,(int)(sqrtf(distance)/4));
        int j;
        for (j=1;j<steps;j++) {
            float t=(float)j/steps;
            CarVec p=cv_add(model.eye,cv_mul(d,t));
            if (terrain(p.x,p.y)>p.z+t) break;
        }
        if (j<steps) continue;
        cars[visible++]=pose;
        if (inside) cabin=pose;
    }
    if (!visible) return;
    if (!model.capacity && !load_wrap(NULL)) return;
    /* Avoid shading obscured fragments at supersampled cockpit resolution.
     * The source art is 32x32. Resolve each visible texel once below. */
    int step=(bm->w+1199)/1200;
    /* Nearby cabin panels fill most of the frame with 32px art. */
    if (cabin && bm->w>=1200) step=SDL_max(step,3);
    model.width=model.stride=(bm->w+step-1)/step;
    model.height=(bm->h+step-1)/step;
    size_t count=(size_t)model.width*model.height;
    if (count>model.capacity) {
        float *depth=SDL_realloc(model.depth,count*sizeof(float));
        if (!depth) return;
        model.depth=depth;
        uint32_t *surface=SDL_realloc(model.surface,count*sizeof(uint32_t));
        if (!surface) return;
        model.surface=surface;
        model.capacity=count;
    }
    memset(model.depth,0,count*sizeof(float));
    model.pixels=model.surface;
    memset(model.pixels,0,count*sizeof(uint32_t));
    model.focal=fx/step;
    model.fy=fy/step;
    int captured=port_gl_shc && port_gl_capturing && port_gl_obj_canvas(bm->bits);
    /* Merge ground shadows first. Then every car and cabin shares the
     * same per-pixel depth buffer, independent of network slot order. */
    begin_shadows();
    for (int i=0;i<visible;i++) {
        if (cars[i]==cabin) continue;
        drive.car=cars[i]->car;
        contacts(&drive.car);
        shadow(1);
    }
    int gpu_shadow=captured && shadow_effect(step);
    for (int i=0;i<visible;i++) {
        const DrivePose *pose=cars[i];
        drive.car=pose->car;
        drive.brake=pose->brake;
        model.frame=(int)(drive.car.time*8)%4;
        if (pose==cabin) interior();
        else {
            coachwork();
            for (int j=0;j<4;j++) wheel(j);
        }
    }
    for (int y=0;y<model.height;y++) {
        const uint32_t *row=model.pixels+y*model.width;
        for (int x=0;x<model.width;x++) {
            uint32_t rgb=row[x];
            unsigned alpha=rgb>>24;
            if (!alpha) continue;
            uint8_t ink=palette_ink(rgb);
            int x1=SDL_min((x+1)*step,bm->w), y1=SDL_min((y+1)*step,bm->h);
            for (int j=y*step;j<y1;j++) {
                uint8_t *line=bm->bits+j*bm->row;
                uint32_t *color=tc && rows && rows[j] ? tc+j*bm->w : NULL;
                for (int i=x*step;i<x1;i++) {
                    if (alpha<255 && gpu_shadow) {
                        port_gl_fxsh[(line+i)-port_gl_sh_base]=(uint16_t)(0x100|line[i]);
                        continue;
                    }
                    uint32_t pixel=rgb;
                    if (alpha<255) {
                        pixel=shade_ground(alpha,line[i],color ? color[i] : 0);
                        ink=palette_ink(pixel);
                    }
                    line[i]=ink;
                    if (color) color[i]=pixel;
                    if (captured) port_gl_cover(line+i,0);
                }
            }
        }
    }
}

void drive_world(const void *view,const void *camera,uint32_t *tc,const uint8_t *rows)
{
    draw_cars(view,camera,tc,rows,0);
}

void drive_match_aux(const void *view,const void *camera)
{
    draw_cars(view,camera,NULL,NULL,1);
}
