/* Mission-local projectiles. Positions here are metres, independent of DOS ordnance IDs. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "g2_a.h"
#include "g2_b2.h"
#include "g2_c.h"
#include "edms.h"
#include "g5_b.h"
#include "port.h"
#include "additions.h"
#include "pba.h"

typedef struct { double x,y,z; } Vec;
typedef struct {
    const ExtraWeapon *weapon;
    int owner, body, wait, after;
    double reach, pending;
    Vec pos, dir, from;
    int target, target_body;
    double age;
    int damaged;
} Shot;
enum { CAPACITY=256 };
static Shot shots[CAPACITY];
static const ExtraWeapon *flash;
static ulong flash_time;
static int trace;
static const ExtraWeapon *last_weapon[4];
static ulong last_time[4];
static unsigned last_delay[4];
static Vec last_aim[4];
static Vec cursor_aim;
static ulong cursor_time;

int arsenal_has_poses(void)
{
    for (int i=0;i<extra_weapon_count;i++) if (extra_weapons[i].pose || extra_weapons[i].mount) return 1;
    return 0;
}

/* Frame zero is the stance. Each trigger runs the animation through recovery once. */
const ExtraWeapon *arsenal_equipped(int member)
{
    if ((unsigned)member>=4) return NULL;
    int e=member ? port_pba_entity[member] : game_player_entity;
    if (e<=0 || e>=GAME_MAX_ENTITIES || !ENT(e)->active || ENT(e)->cls!=1 ||
        (unsigned)ENT(e)->slot>=GAME_MAX_PBA) return NULL;
    uchar *p=(uchar *)&game_pba[ENT(e)->slot];
    int slot=p[0xce];
    if (slot>=4) return NULL;
    const ExtraWeapon *w=chosen_weapon[member][slot];
    return w && w->type==p[0x45+15*slot] ? w : NULL;
}

const void *arsenal_pose(int member,unsigned *clock)
{
    const ExtraWeapon *w=arsenal_equipped(member);
    if (!w || !w->pose) return NULL;
    const PbaRig *rig=w->pose;
    ulong elapsed=game_time-last_time[member];
    *clock=(last_weapon[member]==w && elapsed<(unsigned)rig->period) ? elapsed : 0;
    return rig;
}
static Vec mul(Vec a,double n) { return (Vec){a.x*n,a.y*n,a.z*n}; }
static Vec add(Vec a,Vec b) { return (Vec){a.x+b.x,a.y+b.y,a.z+b.z}; }
static Vec sub(Vec a,Vec b) { return add(a,mul(b,-1)); }
static double length(Vec a) { return sqrt(a.x*a.x+a.y*a.y+a.z*a.z); }
static Vec unit(Vec a) { double n=length(a); return n<1e-6 ? (Vec){1,0,0} : mul(a,1/n); }
static Vec world(fix x,fix y,fix z) { return mul((Vec){x,y,z},6./65536); }
static Vec center(int e) { GameEntity *o=ENT(e); return world(o->x,o->y,o->z); }
static int alive(int e) { return e>0 && e<GAME_MAX_ENTITIES && ENT(e)->active; }

/* Invert the actual render matrix in camera-relative coordinates. The DOS
 * inverse subtracts the absolute elevation after a rounded 1/24 conversion,
 * enough to shift the ray several pixels on high or deep terrain. */
void arsenal_pointer(void *view,void *cam,int sx,int sy,long *x,long *y,long *z)
{
    const FfView *v=view;
    const FfCamera *c=cam;
    if (!c->half_w || !c->half_h) return;
    double u=(double)sx/c->half_w-1,vv=(double)sy/c->half_h-1;
    Vec rows[3];
    for (int i=0;i<3;i++) rows[i]=(Vec){v->m[3*i+2],v->m[3*i],24.*v->m[3*i+1]};
    Vec a=sub(rows[0],mul(rows[2],u)),b=sub(rows[1],mul(rows[2],vv));
    Vec d={a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
    double f=d.x*rows[2].x+d.y*rows[2].y+d.z*rows[2].z;
    if (fabs(f)<1) return;
    d=mul(unit(d),f>0 ? 655360 : -655360);
    *x=v->x+lround(d.x);
    *y=v->y+lround(d.y);
    *z=v->z+lround(d.z);
}

/* Keep the cursor ray separate from the body heading. A real shot briefly
 * overrides it with the direction after target lead and gravity correction. */
void arsenal_track(void *view, void *cam, int sx, int sy)
{
    FfView *v = view;
    fix x = v->x, y = v->y, z = v->z;
    arsenal_pointer(view, cam, sx, sy, &x, &y, &z);
    cursor_aim = sub(world(x,y,z),world(v->x,v->y,v->z));
    cursor_time = game_time;
}

int arsenal_aim(int member, double *heading, double *pitch)
{
    if ((unsigned)member >= 4) return 0;
    Vec d;
    if (last_weapon[member] && game_time-last_time[member] < 300)
        d = last_aim[member];
    else if (!member && game_time-cursor_time < 250)
        d = cursor_aim;
    else return 0;
    if (length(d) < .001) return 0;
    *heading = atan2(d.y,d.x);
    *pitch = atan2(d.z,hypot(d.x,d.y));
    return 1;
}

void arsenal_reset(void)
{
    cursor_aim = (Vec){0};
    memset(shots,0,sizeof shots);
    flash=NULL;
    memset(last_weapon,0,sizeof last_weapon);
    trace=getenv("FREEFALL_TRACE_PROJECTILES")!=NULL;
}

int arsenal_ready(const ExtraWeapon *w, uchar *record, void *store)
{
    if (S16(record,2)<=0) return 1;
    if (game_time<U32(record,10)) return 5;
    long cost=w->cost<<16;
    if (cost && cost>objacc_28B854(store,cost,1,0)) return 3;
    return 0;
}

/* A nonzero return is a collision. -1 includes terrain and map boundaries. */
static int cast(Vec *start,Vec direction,double meters,int body,const ModRound *round)
{
    fix x[3]={start->x*65536,start->y*65536,start->z*65536};
    fix d[3]={direction.x*65536,direction.y*65536,direction.z*65536};
    long ground=0,wall=0;
    bool hit=0;
    fix size=round->style ? (fix)(round->style->radius_mm*65536/1000) : 0x1000;
    int r=EDMS_cast_projectile(x,d,0x640000,0,size,(fix)(meters*65536),
                               body,body,&ground,&wall,&hit);
    Vec end=mul((Vec){x[0],x[1],x[2]},1./65536);
    if (!hit && r<1) {
        if (length(sub(end,*start))<.001) return -1;
        *start=add(*start,mul(direction,meters));
        return 0;
    }
    *start=end;
    long id=ground ? ground : wall;
    int e=r>0 ? phys_ent[r] : id>0 ? id&4095 : 0;
    return alive(e) ? e : -1;
}

static unsigned restore(unsigned value,unsigned max,unsigned points)
{
    if (value>=max) return value;
    return value+points>max ? max : value+points;
}

static void apply(Shot *s,int e,unsigned power)
{
    const ModRound *p=s->weapon->round;
    if (!power || !alive(e) || ENT(e)->cls<1 || ENT(e)->cls>4) return;
    int squad=mod_squad_member(e)>=0;
    if ((p->filter==1 && !squad) || (p->filter==2 && squad)) return;
    uchar *parts,*sys,*armor,*wl;
    long np,ns,nw;
    if (!static_286794(e,&parts,&sys,&np,&ns,&armor,&wl,&nw) || !sys || !U16(sys,3)) return;
    unsigned before=U16(sys,3);
    if (!p->effect) {
        objdmg_impact(e,s->owner,power);
        if (U16(sys,3)<before) s->damaged=1;
    }
    else if (p->effect==1) U16(sys,3)=restore(before,U16(sys,1),power);
    else {
        for (int i=0; i<np; i++,parts+=7)
            if (S16(parts,2)>0) U16(parts,0)=restore(U16(parts,0),U16(parts,2),power);
        for (int i=1; i<ns; i++) {
            uchar *a=sys+5*i;
            U16(a,3)=restore(U16(a,3),U16(a,1),power);
        }
    }
    if (trace) port_log("Payload %d target %d power %d HP %u -> %u at %lu ms\n",p->effect,e,power,before,U16(sys,3),game_time);
    if (p->impulse && ENT(e)->body) {
        Vec v=mul(unit(p->radius ? sub(center(e),s->pos) : s->dir),p->impulse*65536.);
        EDMS_marble_add_I14(ENT(e)->body,v.x,v.y,v.z);
    }
}

static void impact(Shot *s,int direct)
{
    const ModRound *p=s->weapon->round;
    if (trace) port_log("Impact %s entity %d at %.1f %.1f %.1f at %lu ms\n",p->name,direct,s->pos.x,s->pos.y,s->pos.z,game_time);
    unsigned power=p->power;
    /* Same distance curve as weapphys_2D9540, applied to damage only. */
    if (p->style && p->style->attenuate && p->effect==0 &&
        (p->mode==ROUND_RAY || p->mode==ROUND_BOLT)) {
        int pct=100-(int)(100*s->reach/s->weapon->meters);
        if (pct>25) power=power*(116-pct*2/3)/100;
    }
    if (direct>0) apply(s,direct,power);
    if (p->radius) {
        for (int e=game_entities[0].f05; e; e=ENT(e)->f07) {
            if (e==direct || ENT(e)->cls<1 || ENT(e)->cls>4) continue;
            double d=length(sub(center(e),s->pos));
            if (d<=p->radius) apply(s,e,p->falloff ? (unsigned)(power*(1-d/p->radius)+.5) : power);
        }
    }
    s->after=p->style ? p->style->duration : p->mode==ROUND_ORBIT ? 330 : 140;
    if (p->style && p->style->sound && s->owner==game_player_entity)
        SndPlay(U16(WT(p->style->sound),0x16),0,0xff,1,-1,128,0);
}

static Vec aim_center(int target,Vec fallback);
static Vec steer(Shot *s,const RoundStyle *style,double t)
{
    double speed=length(s->dir);
    Vec forward=unit(s->dir);
    if (style->turn && alive(s->target) && ENT(s->target)->body==s->target_body) {
        Vec desired=unit(sub(aim_center(s->target,center(s->target)),s->pos));
        double dot=forward.x*desired.x+forward.y*desired.y+forward.z*desired.z;
        double angle=acos(fmax(-1.,fmin(1.,dot))), limit=style->turn*.01745329252*t;
        if (angle<=limit) forward=desired;
        else {
            Vec normal=sub(desired,mul(forward,dot));
            if (length(normal)<.00001)
                normal=fabs(forward.z)<.9 ? (Vec){-forward.y,forward.x,0} : (Vec){forward.z,0,-forward.x};
            forward=add(mul(forward,cos(limit)),mul(unit(normal),sin(limit)));
        }
    }
    return mul(forward,fmin(4000.,speed+style->boost*t));
}

static void advance(Shot *s,int ms)
{
    const ModRound *p=s->weapon->round;
    if (s->after) {
        if ((s->after-=ms)<=0) s->weapon=NULL;
        return;
    }
    if (!alive(s->owner) || ENT(s->owner)->body!=s->body) { s->weapon=NULL; return; }
    if (s->wait>ms) { s->wait-=ms; return; }
    ms-=s->wait;
    s->wait=0;
    if (p->mode==ROUND_PULSE) {
        s->pos=center(s->owner);
        impact(s,s->owner);
    } else if (p->mode==ROUND_ORBIT) {
        /* A slight tilt keeps the terrain traversal out of its vertical-ray special case. */
        s->dir=unit((Vec){.005,0,-1});
        s->from=sub(s->pos,mul(s->dir,120));
        Vec end=s->from;
        int e=cast(&end,s->dir,124,s->body,p);
        if (e) s->pos=end;
        impact(s,e);
    } else if (p->mode==ROUND_RAY) {
        int e=cast(&s->pos,s->dir,s->reach,s->body,p);
        s->reach=fmax(0.,s->reach-length(sub(s->pos,s->from)));
        impact(s,e);
    } else {
        s->pending+=ms*.001;
        s->from=s->pos;
        while (s->pending>0) {
            double t=fmin(s->pending,.025);
            const RoundStyle *style=p->style;
            double fuse=style && style->fuse ? style->fuse*.001 : 0;
            if (fuse) t=fmin(t,fmax(0.,fuse-s->age));
            int expires=fuse && s->age+t>=fuse-1e-9;
            Vec velocity=style && (style->turn || style->boost) ? steer(s,style,t) : s->dir;
            Vec step=mul(velocity,t);
            step.z-=p->gravity*.05*t*t;
            double n=length(step);
            if (!expires && n<.11 && t<.025) break;
            s->age+=t;
            s->dir=velocity;
            s->pending-=t;
            s->dir.z-=p->gravity*.1*t;
            if (n<.1) {
                if (expires) { impact(s,0); break; }
                continue;
            }
            n=fmin(n,s->reach);
            Vec old=s->pos;
            int e=cast(&s->pos,unit(step),n,s->body,p);
            s->reach-=fmin(n,length(sub(s->pos,old)));
            if (e || expires || s->reach<.1) { impact(s,e); break; }
        }
    }
}

void arsenal_tick(ulong dt)
{
    if (!extra_weapon_count || !dt) return;
    for (int i=0;i<CAPACITY;i++)
        if (shots[i].weapon) advance(shots+i,dt>1000 ? 1000 : dt);
}

/* Aim at the same sphere EDMS tests, then lead a moving lock and compensate
 * gravity over the flight time. An orbital designation stays fixed on the terrain. */
static Vec aim_center(int target,Vec fallback)
{
    fix a[3];
    int body=ENT(target)->body;
    int i=body>0 && body<EDMS_MAX_OBJ ? edms_ph2on[body] : -1;
    Vec pos;
    if (i>=0 && i<EDMS_MAX_OBJ && edms_on2ph[i]==body && edms_I[i][EDMS_IDOF_RADIUS]>0) {
        pos=mul((Vec){edms_S[i][0][0],edms_S[i][1][0],
                       (double)edms_S[i][2][0]+edms_I[i][EDMS_IDOF_PARAM39]},1./65536);
    } else {
        if (!interact_298864(target,a)) return fallback;
        pos=world(a[0],a[1],a[2]+biped_27ED34(target));
    }
    return pos;
}

static Vec locked_direction(Vec origin,int target,const ModRound *p,Vec fallback)
{
    fix vx,vy,vz;
    Vec delta=sub(aim_center(target,add(origin,fallback)),origin);
    if (p->mode==ROUND_ORBIT || (p->mode==ROUND_RAY && !p->wait)) return delta;
    physics_2D3E74(target,&vx,&vy,&vz);
    Vec velocity=world(vx,vy,vz);
    delta=add(delta,mul(velocity,p->wait*.001));
    if (p->mode!=ROUND_BOLT) return delta;
    double t=length(delta)/p->speed;
    double accel=p->style ? p->style->boost : 0;
    Vec aim=delta;
    for (int k=0;k<12;k++) {
        Vec next=add(delta,mul(velocity,t));
        next.z+=.05*p->gravity*t*t;
        double flight=length(next)/p->speed;
        if (accel) {
            double limit=(4000.-p->speed)/accel;
            double dist=(p->speed+4000.)*.5*limit;
            flight=length(next)>dist ? limit+(length(next)-dist)/4000. :
                   (sqrt((double)p->speed*p->speed+2*accel*length(next))-p->speed)/accel;
        }
        if (flight>300 || flight>t*2+.01) break;
        aim=next;
        if (fabs(flight-t)<.0001) break;
        t=flight;
    }
    return aim;
}

int arsenal_fire(const ExtraWeapon *w,uchar *record,void *store,int owner,
                 long x,long y,long z,long tx,long ty,long tz,int target,int real)
{
    if (!alive(owner) || !ENT(owner)->body) return 6;
    fix aim[3]={tx,ty,tz};

    Vec origin=world(x,y,z),delta=sub(world(aim[0],aim[1],aim[2]),origin);
    const ModRound *p=w->round;
    if (alive(target) && p->mode!=ROUND_PULSE) delta=locked_direction(origin,target,p,delta);
    if (!real) return p->mode!=ROUND_PULSE && length(delta)>w->meters ? 6 : 0;
    int free_count=0;
    for (int i=0;i<CAPACITY;i++) if (!shots[i].weapon) free_count++;
    if (free_count<(int)w->count) return 5;
    if (w->cost) objacc_28B854(store,w->cost<<16,0,1);
    int member=mod_squad_member(owner);
    unsigned delay=w->delay;
    if (member>=0) {
        /* Five steps up to full speed. Only successful, closely spaced
         * shots advance the motor. Release or swap to reset it. */
        if (w->min_delay && last_weapon[member]==w &&
            game_time-last_time[member] <= last_delay[member]+150) {
            unsigned step=(w->delay-w->min_delay+4)/5;
            delay=last_delay[member]>w->min_delay+step ? last_delay[member]-step : w->min_delay;
        }
        last_delay[member]=delay;
        last_aim[member]=delta;
        last_weapon[member]=w;
        last_time[member]=game_time;
    }
    U32(record,10)=game_time+delay;
    if (owner==game_player_entity) {
        flash=w;
        flash_time=game_time;
        if (w->sound) SndPlay(U16(WT(w->sound),0x16),0,0xff,1,-1,128,0);
    }
    if (trace) port_log("Fire %s x%u mode %u owner %d lock %d delta %.2f %.2f %.2f\n",w->name,w->count,p->mode,owner,target,delta.x,delta.y,delta.z);
    Vec axis=unit(delta),side=unit((Vec){-axis.y,axis.x,0});
    Vec up={-axis.z*side.y,axis.z*side.x,axis.x*side.y-axis.y*side.x};
    if (w->recoil) {
        Vec v=mul(axis,-65536.*w->recoil);
        EDMS_marble_add_I14(ENT(owner)->body,v.x,v.y,v.z*.25);
    }
    unsigned j=0;
    for (int i=0;i<CAPACITY && j<w->count;i++) {
        Shot *s=shots+i;
        if (s->weapon) continue;
        double angle=j*2.39996323;
        double a=w->spread*.00174532925*(w->count==1 ? 0 : sqrt(j/(w->count-1.)));
        Vec radial=add(mul(side,cos(angle)),mul(up,sin(angle)));
        Vec dir=unit(add(mul(axis,cos(a)),mul(radial,sin(a))));
        *s=(Shot){w,owner,ENT(owner)->body,p->wait,0,w->meters,0,origin,dir,origin,0,0,0,0};
        if (alive(target)) { s->target=target; s->target_body=ENT(target)->body; }
        if (p->mode==ROUND_BOLT) s->dir=mul(dir,p->speed);
        if (p->mode==ROUND_ORBIT) {
            if (!cast(&s->pos,dir,s->reach,s->body,p))
                s->pos=add(origin,mul(dir,fmin(length(delta),s->reach)));
        }
        advance(s,0);
        j++;
    }
    return 0;
}


typedef struct {
    FfView *view;
    uchar *bits;
    int row,w,h;
    unsigned *tc;
    const uchar *rows;
} Surface;

static void pixel(Surface *f,int x,int y,int c)
{
    if ((unsigned)x>=(unsigned)f->w || (unsigned)y>=(unsigned)f->h) return;
    f->bits[y*f->row+x]=c;
    if (f->tc && f->rows[y]) f->tc[y*f->w+x]=0;
}

static void line(Surface *f,int x,int y,int tx,int ty,int color,int size)
{
    int n=abs(tx-x)>abs(ty-y)?abs(tx-x):abs(ty-y);
    if (!n) n=1;
    for (int i=0;i<=n;i++) {
        int px=x+(int)((double)(tx-x)*i/n), py=y+(int)((double)(ty-y)*i/n);
        for (int j=0;j<size;j++) {
            pixel(f,px+j-size/2,py,color);
            if (j!=size/2) pixel(f,px,py+j-size/2,color);
        }
    }
}

static int project(Surface *f,Vec point,int *x,int *y)
{
    FfView *v=f->view;
    Vec d=sub(point,world(v->x,v->y,v->z));
    double p[3];
    for (int i=0;i<3;i++)
        /* ffpipe stores the vertical column already negated and scaled by 1/24. */
        p[i]=d.y*v->m[3*i]+24*d.z*v->m[3*i+1]+d.x*v->m[3*i+2];
    if (p[2]<.025*65536) return 0;
    *x=(int)(f->w*.5*(1+fmax(-3,fmin(3,p[0]/p[2]))));
    *y=(int)(f->h*.5*(1+fmax(-3,fmin(3,p[1]/p[2]))));
    return 1;
}

static void round_sprite(Surface *f,int x,int y,const uchar *pixels,int size)
{
    for (int j=0; j<size; ++j) {
        int sy=j*ROUND_SIDE/size;
        for (int i=0; i<size; ++i) {
            int c=pixels[sy*ROUND_SIDE+i*ROUND_SIDE/size];
            if (c) pixel(f,x+i-size/2,y+j-size/2,c);
        }
    }
}

void arsenal_draw(void *view,uchar *bits,int stride,int width,int height,unsigned *tc,const uchar *rows)
{
    if (!extra_weapon_count || !bits || width<=0 || height<=0 || stride<width) return;
    Surface f={view,bits,stride,width,height,tc,rows};
    const ExtraWeapon *w=mod_player_weapon(NULL);
    int scale=1+height/400;
    int held=w && w->held;
    int left=0,top=0,sw=0,sh=0,mx=0,my=0;
    ulong elapsed=game_time-flash_time;
    if (held) {
        left=width*w->left/100;
        top=height*w->top/100;
        sw=width*w->width/100;
        sh=height*w->width/100;
        if (w->attack) {
            double phase=6.28318530718*(game_time%w->cycle)/w->cycle;
            double recoil=0;
            if (w==flash && elapsed<w->attack+w->recovery)
                recoil=elapsed<w->attack ? (double)elapsed/w->attack :
                    1.-(double)(elapsed-w->attack)/w->recovery;
            recoil=recoil*recoil*(3-2*recoil);
            left+=(int)(width*.001*(w->pull*recoil+.5*w->bob*sin(phase)));
            top+=(int)(height*.001*(w->bob*cos(phase)-w->lift*recoil));
        } else if (w==flash && elapsed<150) top+=(150-elapsed)*height*w->recoil/150000;
        mx=left+sw*w->mx/100;
        my=top+sh*w->my/100;
    }
    for (int i=0;i<CAPACITY;i++) {
        Shot *s=shots+i;
        if (!s->weapon) continue;
        const ModRound *p=s->weapon->round;
        int x,y,a,b;
        if (s->wait && p->mode!=ROUND_ORBIT) continue;
        if (!project(&f,s->pos,&x,&y)) continue;
        int size=p->width*scale;
        if (!s->wait && p->mode!=ROUND_PULSE) {
            Vec start=s->from;
            if (p->style && p->mode==ROUND_BOLT) {
                double trail=fmin(p->style->trail,s->weapon->meters-s->reach);
                start=sub(s->pos,mul(unit(s->dir),trail));
            }
            int visible=project(&f,start,&a,&b);
            if (held && w==s->weapon && p->mode==ROUND_RAY && s->owner==game_player_entity) {
                a=mx; b=my; visible=1;
            }
            if (visible && !(p->mode==ROUND_BOLT && p->style && !p->style->trail))
                line(&f,a,b,x,y,p->color,size);
            else if (p->mode==ROUND_ORBIT) line(&f,x,0,x,y,p->color,size);
        }
        if (p->style && !s->wait) {
            const RoundStyle *v=p->style;
            int diameter=v->size*scale;
            if (p->mode==ROUND_PULSE) { x=width/2; y=height/2; }
            if (!s->after && v->flight) {
                unsigned k=((unsigned)(s->age*1000+.5)/v->interval)%v->flight;
                round_sprite(&f,x,y,v->art+k*ROUND_PIXELS,diameter);
                continue;
            }
            if (s->after) {
                if (v->impact) {
                    unsigned k=(v->duration-s->after)*v->impact/v->duration;
                    round_sprite(&f,x,y,v->art+(v->flight+k)*ROUND_PIXELS,diameter);
                } else {
                    double t=1.-(double)s->after/v->duration;
                    int radius=(int)((.25+t)*diameter);
                    for (int j=0; j<32; j++) {
                        double u=j*.19634954,v2=(j+1)*.19634954;
                        line(&f,x+cos(u)*radius,y+sin(u)*radius,x+cos(v2)*radius,y+sin(v2)*radius,p->color,scale);
                    }
                }
                /* The target bar has only twelve steps. Confirm even a small
                 * hit on the first impact frame, before a bar segment moves. */
                if (s->damaged && s->owner==game_player_entity && v->duration-s->after<80) {
                    int d=3*scale;
                    line(&f,x-d,y-d,x+d,y+d,0x44,scale);
                    line(&f,x-d,y+d,x+d,y-d,0x44,scale);
                }
                continue;
            }
        }
        int r=s->wait ? scale*(6+s->wait/150%6) : s->after ? size+scale*4 : size;
        if (p->mode==ROUND_PULSE) { x=width/2; y=height/2; r=scale*(150-s->after)/3; }
        line(&f,x-r,y,x+r,y,p->color,scale);
        line(&f,x,y-r,x,y+r,p->color,scale);
    }
    if (!held) return;
    for (int y=0;y<sh && top+y<height;y++)
        for (int x=0;x<sw && left+x<width;x++) {
            int c=w->art[(y*ART_H/sh)*ART_W+x*ART_W/sw];
            if (c) pixel(&f,left+x,top+y,c);
        }
    if (w==flash && elapsed<95) {
        line(&f,mx-6*scale,my,mx+6*scale,my,w->round->color,scale*3);
        line(&f,mx,my-7*scale,mx,my+7*scale,w->round->color,scale*2);
    }
}
