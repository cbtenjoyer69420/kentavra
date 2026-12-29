/* Visual attachments use the pose renderer's joint coordinates and game palette. */
#include "g6_b.h"
#include "3d_a.h"
#include "weapon_mount.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

static int word(const unsigned char *d) { return d[0]+256*d[1]; }
int weapon_mount_read(WeaponMount *out,const unsigned char *d,unsigned n)
{
    if (n<34 || memcmp(d,"KWM1",4)) return 0;
    int a[15];
    for (int i=0;i<15;i++) a[i]=(short)word(d+4+2*i);
    if (a[0]<1 || a[0]>2 || (unsigned)a[1]>79 || (unsigned)a[2]>79 ||
        (unsigned)a[3]>1 || a[4]<5 || a[4]>400 || (unsigned)a[5]>100 ||
        (unsigned)a[6]>100 || (unsigned)a[13]>MOUNT_VERTS || (unsigned)a[14]>MOUNT_FACES) return 0;
    for (int i=7;i<13;i++) if (abs(a[i])>(i<10 ? 400 : 180)) return 0;
    *out=(WeaponMount){a[0],a[1],a[2],a[3],a[4],a[5],a[6],a[7],a[8],a[9],
                       a[10],a[11],a[12],a[13],a[14]};
    const unsigned char *p=d+34;
    if (out->kind==1) {
        if (a[13] || a[14] || n<34+sizeof out->pixels) return 0;
        memcpy(out->pixels,p,sizeof out->pixels);
        return 34+sizeof out->pixels;
    }
    if (a[13]<3 || !a[14] || n<34u+6*a[13]+7*a[14]) return 0;
    for (int i=0;i<out->vertices;i++)
        for (int j=0;j<3;j++,p+=2) {
            int v=(short)word(p);
            if (abs(v)>1000) return 0;
            out->obj.xyz[i][j]=v;
        }
    for (int i=0;i<out->faces;i++) {
        for (int j=0;j<3;j++,p+=2) {
            int k=word(p);
            if (k>=out->vertices) return 0;
            out->obj.tri[i][j]=k;
        }
        out->obj.color[i]=*p++;
    }
    return (int)(p-d);
}

typedef struct { double x,y,z; } Point;
typedef struct { double depth; int id; } Face;
static int order_faces(const void *left,const void *right)
{
    const Face *a=left,*b=right;
    return (a->depth<b->depth)-(a->depth>b->depth);
}
static Point screen_point(g3s_vector p)
{
    g3s_point *pt=g3_transform_point(&p);
    Point out={0};
    if (pt->z>0 && (pt->p3_flags&PF_PROJECTED))
        out=(Point){pt->sx/65536.,pt->sy/65536.,pt->z};
    g3_free_point(pt);
    return out;
}
static void rotate(double *x,double *y,double angle)
{
    double c=cos(angle),s=sin(angle),old=*x;
    *x=c*old-s**y;
    *y=s*old+c**y;
}
static void triangle(grs_bitmap *b,Point a,Point c,Point d,int color)
{
    int x0=fmax(0,floor(fmin(a.x,fmin(c.x,d.x)))),x1=fmin(b->w-1,ceil(fmax(a.x,fmax(c.x,d.x))));
    int y0=fmax(0,floor(fmin(a.y,fmin(c.y,d.y)))),y1=fmin(b->h-1,ceil(fmax(a.y,fmax(c.y,d.y))));
    double u=c.x-a.x,v=c.y-a.y,w=d.x-a.x,t=d.y-a.y,det=u*t-v*w;
    if (fabs(det)<.001) return;
    for (int y=y0;y<=y1;y++) {
        double rx=x0+.5-a.x,ry=y+.5-a.y;
        double p=(rx*t-ry*w)/det,q=(u*ry-v*rx)/det;
        for (int x=x0;x<=x1;x++,p+=t/det,q-=v/det)
            if (p>=0 && q>=0 && p+q<=1) b->bits[y*b->row+x]=color;
    }
}
void weapon_mount_draw(const WeaponMount *m,const void *skeleton)
{
    const Skel *sk=skeleton;
    grs_bitmap *b=&grd_canvas->bm;
    if (sk->njoint<16 || m->joint>=sk->njoint || m->parent>=sk->njoint ||
        b->type!=BMT_FLAT8 || !b->bits || b->row<b->w) return;
    const g3s_vector *j=sk->joint;
    g3s_vector a=j[m->joint],parent=j[m->parent];
    double rx=(double)j[11].x-j[10].x,rz=(double)j[11].z-j[10].z;
    double span=hypot(rx,rz);
    if (span<1 || span>65536) return;
    double yaw=m->yaw*.01745329252,pitch=m->pitch*.01745329252,roll=m->roll*.01745329252;
    if (m->follow) {
        double dx=(double)a.x-parent.x,dz=(double)a.z-parent.z;
        yaw+=atan2(dx*rx+dz*rz,dz*rx-dx*rz);
        pitch+=atan2((double)parent.y-a.y,hypot(dx,dz));
    }
    a.x+=(fix)((m->right*rx-m->forward*rz)*.01);
    a.z+=(fix)((m->right*rz+m->forward*rx)*.01);
    a.y-=(fix)(span*m->up*.01);
    if (m->kind==1) {
        Point p=screen_point(a);
        if (!p.z) return;
        g3s_vector tip=a;
        tip.x+=(fix)((sin(yaw)*rx-cos(yaw)*rz)*cos(pitch));
        tip.z+=(fix)((sin(yaw)*rz+cos(yaw)*rx)*cos(pitch));
        tip.y-=(fix)(span*sin(pitch));
        Point end=screen_point(tip);
        if (!end.z) return;
        double dx=end.x-p.x,dy=end.y-p.y;
        double width=fabs((double)_scrw*_matrix_scale.x*span/p.z/4294967296.)*m->size*.01;
        if (width<1 || width>b->w*2) return;
        double angle=atan2(dy,dx)+roll,c=cos(angle)*ART_W/width,s=sin(angle)*ART_W/width;
        int flip=dx<0 ? -1 : 1;
        int x0=fmax(0,p.x-width*1.2),x1=fmin(b->w-1,p.x+width*1.2);
        int y0=fmax(0,p.y-width*1.2),y1=fmin(b->h-1,p.y+width*1.2);
        for (int y=y0;y<=y1;y++) for (int x=x0;x<=x1;x++) {
            int u=floor(m->grip_x*1.6+(x-p.x)*c+(y-p.y)*s);
            int v=floor(m->grip_y*.96+flip*((y-p.y)*c-(x-p.x)*s));
            if ((unsigned)u<ART_W && (unsigned)v<ART_H && m->pixels[v*ART_W+u])
                b->bits[y*b->row+x]=m->pixels[v*ART_W+u];
        }
        return;
    }
    Point pts[MOUNT_VERTS];
    Face faces[MOUNT_FACES];
    for (int i=0;i<m->vertices;i++) {
        const short *v=m->obj.xyz[i];
        double x=v[0]*.001,y=v[1]*.001+.5-m->grip_x*.01,z=v[2]*.001-.5+m->grip_y*.01;
        rotate(&x,&z,roll);
        rotate(&y,&z,pitch);
        rotate(&y,&x,yaw);
        g3s_vector pt=a;
        pt.x+=(fix)((x*rx-y*rz)*m->size*.01);
        pt.z+=(fix)((x*rz+y*rx)*m->size*.01);
        pt.y-=(fix)(z*span*m->size*.01);
        pts[i]=screen_point(pt);
    }
    int count=0;
    for (int i=0;i<m->faces;i++) {
        const unsigned short *t=m->obj.tri[i];
        if (pts[t[0]].z && pts[t[1]].z && pts[t[2]].z)
            faces[count++]=(Face){pts[t[0]].z+pts[t[1]].z+pts[t[2]].z,i};
    }
    qsort(faces,count,sizeof *faces,order_faces);
    for (int i=0;i<count;i++) {
        int k=faces[i].id;
        const unsigned short *t=m->obj.tri[k];
        triangle(b,pts[t[0]],pts[t[1]],pts[t[2]],m->obj.color[k]);
    }
}
