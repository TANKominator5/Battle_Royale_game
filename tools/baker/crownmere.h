/* Crownmere Hall, baked in house-local metres. The same layout emits mesh
 * and solid boxes; far geometry keeps the silhouette without the interior. */
static const double crown_stone[3] = { 242, 214, 178 }, crown_cream[3] = { 255, 239, 209 };
static const double crown_navy[3] = { 35, 64, 90 }, crown_gold[3] = { 231, 171, 66 };
static const double crown_wine[3] = { 158, 49, 64 }, crown_jade[3] = { 42, 100, 94 };
static const double crown_wood[3] = { 136, 91, 61 }, crown_dark[3] = { 31, 46, 60 };
static const double crown_floor = 4.2, crown_top = 12.6;
enum { CROWN_SOLID = MAP_COLL_MOVE | MAP_COLL_SHOT | MAP_COLL_CAMERA,
       CROWN_DECK = CROWN_SOLID | MAP_COLL_FLOOR,
       CROWN_ROOF = MAP_COLL_SHOT | MAP_COLL_CAMERA,
       CROWN_LATTICE = 4 };

typedef struct Crown {
    HEmit *mesh;
    Bytes *coll;
    const House *house;
    uint16_t owner;
    int far;
} Crown;

static void local_box(Bytes *b, const House *h, double lx0, double lz0, double lx1, double lz1,
                      double y0, double y1, uint8_t flags, uint16_t owner);
static void wall_colliders(Bytes *coll, const House *h, int hi, const WallSpec *w, DoorRec *doors, int *ndoors);

static void crown_box(Crown *c, double x0, double x1, double z0, double z1, double y0, double y1,
                      const double rgb[3], uint8_t flags, int inside)
{
    if (c->coll && flags)
        local_box(c->coll, c->house, x0, z0, x1, z1, y0, y1, flags, c->owner);
    if (!c->mesh || !rgb) return;
    hquad(c->mesh, x0, x1, z0, z1, y1, 1, rgb, inside, 28);
    hquad(c->mesh, x0, x1, z0, z1, y0, 0, rgb, inside, 18);
    const double p[][4][3] = {
        {{x0,y0,z0},{x1,y0,z0},{x1,y1,z0},{x0,y1,z0}},
        {{x1,y0,z1},{x0,y0,z1},{x0,y1,z1},{x1,y1,z1}},
        {{x0,y0,z1},{x0,y0,z0},{x0,y1,z0},{x0,y1,z1}},
        {{x1,y0,z0},{x1,y0,z1},{x1,y1,z1},{x1,y1,z0}}
    };
    for (int i = 0; i < 4; ++i) quad(c->mesh, p[i], i == 2 ? -1 : i == 3, 0,
                                     i == 0 ? -1 : i == 1, rgb, inside, 18);
}

static void crown_slab(Crown *c, double x0, double x1, double z0, double z1, double y,
                       const double rgb[3])
{
    if (c->coll) local_box(c->coll,c->house,x0,z0,x1,z1,y-.22,y,CROWN_DECK,c->owner);
    if (c->mesh && rgb) {
        hquad(c->mesh,x0,x1,z0,z1,y,1,rgb,0,24);
        hquad(c->mesh,x0,x1,z0,z1,y-.22,0,rgb,1,24);
    }
}

/* A band, pitched roof or dome ring. Offset rings give the roof its facets
 * without adding trim geometry to every rib. */
static void crown_ring(Crown *c, double x, double z, double a, double b, double y,
                       double A, double B, double Y, int n, const double rgb[3], int ribs)
{
    if (!c->mesh) return;
    const double turn = 6.283185307179586;
    for (int i = 0; i < n; ++i) {
        const double t = (i + 0.5) * turn / n, u = t + turn / n;
        const double sx = cos(t), sz = sin(t), ex = cos(u), ez = sin(u);
        const double p[4][3] = {{x+a*sx,y,z+b*sz},{x+a*ex,y,z+b*ez},
                                {x+A*ex,Y,z+B*ez},{x+A*sx,Y,z+B*sz}};
        const int points = A == 0 && B == 0 ? 3 : 4;
        const double ny = y == Y ? 1.0 : (A < a ? .63 : 0.0);
        const double nx = (sx + ex) * .5, nz = (sz + ez) * .5;
        poly(c->mesh, p, points, nx, ny, nz, rgb, 0, 22);
        if (ribs && !c->far && i % 2 == 0) {
            const double rib[4][3] = {
                {x+(a+.016)*sx,y,z+(b+.016)*sz},
                {x+(a+.016)*cos(t+.022),y,z+(b+.016)*sin(t+.022)},
                {x+(A+.016)*cos(t+.022),Y,z+(B+.016)*sin(t+.022)},
                {x+(A+.016)*sx,Y,z+(B+.016)*sz}
            };
            quad(c->mesh, rib, nx, ny, nz, crown_gold, 0, 0);
        }
    }
}

typedef struct CrownOpening { double u, width, sill, head; int kind; } CrownOpening;

/* Straight walls use the existing opening spans and the same camera-only
 * panes as the other playable buildings. Chamfered tower corners use short
 * overlapping boxes for movement, instead of filling the corner with a box. */
static void crown_wall(Crown *c, double ax, double az, double bx, double bz, double y, double Y,
                       const CrownOpening *open, int n, int interior)
{
    WallSpec w = {0};
    w.ax = ax; w.az = az; w.bx = bx; w.bz = bz;
    const double dx = bx-ax, dz = bz-az;
    w.len = sqrt(dx*dx + dz*dz);
    w.nx = dz/w.len; w.nz = -dx/w.len; w.t = .23;
    w.vb = y; w.vt = Y; w.n = n; w.partition = interior;
    for (int i = 0; i < n; ++i) {
        w.u0[i] = open[i].u - open[i].width*.5;
        w.u1[i] = open[i].u + open[i].width*.5;
        w.v0[i] = y + open[i].sill;
        w.v1[i] = y + open[i].head;
        w.kind[i] = open[i].kind == CROWN_LATTICE ? OPEN_GAP : open[i].kind;
    }
    if (c->coll) {
        if (dx == 0 || dz == 0) {
            int no_doors = 0;
            wall_colliders(c->coll, c->house, c->owner, &w, NULL, &no_doors);
            for (int i = 0; i < n; ++i) if (open[i].kind == CROWN_LATTICE) {
                double p[3], q[3];
                wall_pt(&w,w.u0[i],w.v0[i],0,p); wall_pt(&w,w.u1[i],w.v1[i],w.t,q);
                local_box(c->coll,c->house,p[0],p[2],q[0],q[2],p[1],q[1],MAP_COLL_MOVE | MAP_COLL_CAMERA,c->owner);
            }
        } else {
            for (int i = 0; i < 3; ++i) {
                const double a = i/3.0, b = (i+1)/3.0;
                local_box(c->coll, c->house, ax+fmin(dx*a,dx*b)-.12, az+fmin(dz*a,dz*b)-.12,
                          ax+fmax(dx*a,dx*b)+.12, az+fmax(dz*a,dz*b)+.12, y, Y, CROWN_SOLID, c->owner);
            }
        }
        return;
    }
    const double *base = interior ? crown_wood : crown_stone;
    if (c->far) {
        if (interior) return;
        wall_rect(c->mesh, &w, 0, w.len, y, Y, 0, 0, base, 36);
        for (int i = 0; i < n; ++i)
            wall_rect(c->mesh, &w, w.u0[i], w.u1[i], w.v0[i], w.v1[i], -.036, 0, crown_dark, 0);
        return;
    }
    double spans[32][4];
    const int count = wall_solids(&w, spans);
    for (int i = 0; i < count; ++i) {
        const double *s = spans[i];
        wall_rect(c->mesh, &w, s[0], s[1], s[2], s[3], 0, 0, base, 35);
    }
    for (int i = 0; i < n; ++i) {
        /* The arch shoulders are above the clear path through the opening. */
        const double l = w.u0[i], r = w.u1[i], bottom = w.v0[i], top = w.v1[i];
        if (open[i].kind != OPEN_GAP && !interior) {
            double p[4][3];
            wall_pt(&w,l-.12,bottom,-.13,p[0]); wall_pt(&w,r+.12,bottom,-.13,p[1]);
            wall_pt(&w,r+.12,bottom,w.t+.05,p[2]); wall_pt(&w,l-.12,bottom,w.t+.05,p[3]);
            quad(c->mesh,p,0,1,0,crown_cream,0,18);
        }
        if (open[i].kind == CROWN_LATTICE) {
            const double mid = (l+r)*.5;
            wall_rect(c->mesh,&w,mid-.052,mid+.052,bottom,top,.07,0,crown_gold,0);
            wall_rect(c->mesh,&w,l,r,(top+bottom)*.5-.047,(top+bottom)*.5+.047,.07,0,crown_gold,0);
        }
        if (!interior) {
            const double a = (r-l)*.24;
            for (int j = 0; j < 2; ++j) {
                const double u = j ? r : l;
                double p[4][3];
                wall_pt(&w,u,top-a,-.015,p[0]); wall_pt(&w,u,top+.012,-.015,p[1]);
                wall_pt(&w,u+(j ? -a : a),top+.012,-.015,p[2]);
                poly(c->mesh,p,3,w.nx,0,w.nz,crown_cream,0,0);
            }
        }
    }
}

static void crown_front(Crown *c, int side, int level, int part)
{
    CrownOpening bays[] = {{2,1.42,.82,3,OPEN_WINDOW},{4.95,1.42,.82,3,OPEN_WINDOW},
                           {8.9,1.42,.82,3,OPEN_WINDOW},{12,2.8,.82,3.35,OPEN_WINDOW},
                           {15.1,1.42,.82,3,OPEN_WINDOW},{19.05,1.42,.82,3,OPEN_WINDOW},
                           {22,1.42,.82,3,OPEN_WINDOW}};
    const double x0 = side*part*9 + side*(part ? 3 : 6);
    const double x1 = side*part*9 - side*(part ? 3 : 6);
    const double offset = 12 - x0*side, length = fabs(x1-x0);
    if (level == 0) {
        bays[3].sill = 0; bays[3].kind = OPEN_GAP;
        if (side < 0) {
            bays[1].sill = bays[5].sill = 0;
            bays[1].kind = bays[5].kind = OPEN_GAP;
        }
        for (int i = 0; i < 7; ++i) {
            if (bays[i].kind == OPEN_WINDOW) bays[i].sill += .4;
            bays[i].head += .4;
        }
    }
    if (side > 0 && level == 1) {
        bays[3].sill = 0; bays[3].kind = OPEN_GAP;
    }
    /* A lattice keeps the portico roof, lake balustrade and stair head
     * clear of vault endpoints while retaining light through these bays. */
    if (side > 0 || level == 2) {
        bays[2].kind = bays[4].kind = CROWN_LATTICE;
        if (level == 2) bays[3].kind = CROWN_LATTICE;
    }
    const double y = level * crown_floor;
    if (c->far) {
        if (!level) crown_wall(c,x0,side*6,x1,side*6,-.4,crown_top,NULL,0,0);
        WallSpec w = {0};
        w.ax = x0; w.az = w.bz = side*6; w.bx = x1; w.len = length; w.nz = side;
        wall_rect(c->mesh,&w,length*.5-1.5,length*.5+1.5,y+.86,y+3.08,-.045,0,crown_dark,0);
        return;
    }
    int count = 0;
    for (int i = 0; i < 7; ++i) if (bays[i].u > offset && bays[i].u < offset + length) {
        bays[count] = bays[i]; bays[count++].u -= offset;
    }
    crown_wall(c,x0,side*6,x1,side*6,level ? y : -.4,y+crown_floor,bays,count,0);
    if (c->mesh && level) {
        WallSpec w = {0};
        w.ax=x0; w.az=w.bz=side*6; w.bx=x1; w.len=length; w.nz=side;
        wall_rect(c->mesh,&w,0,length,y-.21,y-.05,-.105,0,crown_cream,0);
        wall_rect(c->mesh,&w,0,length,y-.05,y+.028,-.114,0,crown_gold,0);
    }
}

static void crown_tower(Crown *c, int side, double z)
{
    const double x = side*14.6;
    const double p[8][2] = {{-1.53,-2.6},{1.53,-2.6},{2.6,-1.53},{2.6,1.53},
                            {1.53,2.6},{-1.53,2.6},{-2.6,1.53},{-2.6,-1.53}};
    const int passage = side > 0 ? 6 : 2;
    const CrownOpening win = {1.53,1.36,.85,3.02,OPEN_WINDOW}, door = {1.53,1.8,0,2.65,OPEN_GAP};
    const double high = crown_top + (z < 0 ? 3.8 : 3.2);
    if (c->far) {
        crown_ring(c,x,z,2.815,2.815,-.4,2.815,2.815,crown_top,8,crown_stone,0);
        crown_ring(c,x,z,3.02,3.02,crown_top,0,0,high+.48,8,crown_navy,0);
        return;
    }
    for (int level = 0; level < 3; ++level) {
        const double y = level*crown_floor;
        for (int i = 0; i < 8; ++i) {
            const int j = (i+1)%8;
            if (i == passage) continue;
            const CrownOpening *o = (i == 2 || i == 6 || (z < 0 && i == 0) || (z > 0 && i == 4)) ? &win : NULL;
            crown_wall(c,x+p[i][0],z+p[i][1],x+p[j][0],z+p[j][1],y,
                       y+crown_floor,o,o != NULL,0);
            if (!level && c->mesh)
                crown_wall(c,x+p[i][0],z+p[i][1],x+p[j][0],z+p[j][1],-.4,0,NULL,0,0);
        }
        const int a = passage, b = (a+1)%8;
        crown_wall(c,x+p[a][0],z+p[a][1],x+p[b][0],z+p[b][1],y,y+crown_floor,&door,1,1);
        crown_slab(c,x-2.6,x+2.6,z-1.53,z+1.53,y,crown_cream);
        for (int s = -1; s <= 1; s += 2)
            crown_slab(c,x-1.53,x+1.53,z+(s < 0 ? -2.6 : 1.53),z+(s < 0 ? -1.53 : 2.6),y,crown_cream);
    }
    crown_ring(c,x,z,2.94,2.94,crown_top-.26,2.98,2.98,crown_top,8,crown_cream,0);
    crown_ring(c,x,z,3.02,3.02,crown_top,2.28,2.28,crown_top+.58,8,crown_navy,1);
    crown_ring(c,x,z,2.28,2.28,crown_top+.58,.20,.20,high,8,crown_navy,1);
    crown_ring(c,x,z,.23,.23,high-.09,0,0,high+.64,8,crown_gold,0);
    for (int i = 0; i < 3; ++i) {
        const double r = 2.53 - i*.78, y = crown_top + (high-crown_top)*(i/3.0);
        crown_box(c,x-r,x+r,z-r,z+r,y,y+(high-crown_top)/3.0,NULL,CROWN_ROOF,0);
    }
}

static void crown_roof(Crown *c)
{
    const int n = c->far ? 8 : 16;
    const int bands = c->far ? 2 : 4;
    for (int i = 0; i < bands; ++i) {
        const double a = i * 1.57079632679/bands, b = (i+1) * 1.57079632679/bands;
        crown_ring(c,0,0,5.18*cos(a),5.18*cos(a),14.38+4.6*sin(a),
                   i == bands-1 ? 0 : 5.18*cos(b), i == bands-1 ? 0 : 5.18*cos(b),14.38+4.6*sin(b),n,crown_navy,1);
    }
    crown_ring(c,0,0,5.02,5.02,crown_top,5.02,5.02,14.34,n,crown_cream,0);
    if (!c->far) crown_ring(c,0,0,5.22,5.22,14.25,5.22,5.22,14.42,n,crown_gold,0);
    crown_ring(c,0,0,.67,.67,18.78,.67,.67,19.72,8,crown_dark,0);
    crown_ring(c,0,0,.77,.77,19.72,0,0,20.65,8,crown_gold,0);
    for (int i = 0; i < 4; ++i) {
        const double r = 5.02 - i*.62;
        crown_box(c,-r,r,-r,r,14.32+i*1.05,15.37+i*1.05,NULL,CROWN_ROOF,0);
    }
    if (c->far) return;
    for (int i = 0; c->mesh && i < 16; ++i) {
        const double t = i*.3926990817, u = (i+1)*.3926990817;
        const double x = cos(t), z = sin(t), X = cos(u), Z = sin(u);
        const double a = 6.08/fmax(fabs(x),fabs(z)), b = 6.08/fmax(fabs(X),fabs(Z));
        const double p[4][3] = {{a*x,crown_top,a*z},{b*X,crown_top,b*Z},
                                {4.87*X,crown_top,4.87*Z},{4.87*x,crown_top,4.87*z}};
        quad(c->mesh,p,0,1,0,crown_navy,0,26);
    }
    for (int s = -1; s <= 1; s += 2) {
        crown_slab(c,-6.06,6.06,s < 0 ? -6.06 : 4.87,s < 0 ? -4.87 : 6.06,crown_top,NULL);
        crown_slab(c,s < 0 ? -6.06 : 4.87,s < 0 ? -4.87 : 6.06,-4.87,4.87,crown_top,NULL);
    }
}

static void crown_wing_roof(Crown *c, int s)
{
    const double x = s*9.05;
    if (!c->far) crown_ring(c,x,0,5.65,8.68,crown_top-.13,4.24,6.72,crown_top+.12,4,crown_cream,0);
    crown_ring(c,x,0,4.44,8.68,crown_top+.12,3.42,5.85,14.18,4,crown_navy,0);
    crown_ring(c,x,0,3.42,5.85,14.18,0,4.55,14.75,4,crown_navy,0);
    crown_box(c,x-3.14,x+3.14,-6,6,crown_top-.22,crown_top,NULL,CROWN_DECK,0);
    crown_box(c,x-2.8,x+2.8,-5,5,crown_top,14.18,NULL,CROWN_ROOF,0);
}

/* One axial stair from the portico, then two returns beside the gallery.
 * All three share the same landing lines and have a solid plinth. */
static const double stair_front = -2.65, stair_back = 3.05;
static const double stair_edge = 2.06, return_edge = 3.72;

static void crown_stairs(Crown *c, int side)
{
    const double base = side ? crown_floor : 0, dir = side ? -1 : 1;
    const double start = side ? stair_back : stair_front, end = side ? stair_front : stair_back;
    const double left = side < 0 ? -6 : side ? return_edge : -stair_edge;
    const double right = side > 0 ? 6 : side ? -return_edge : stair_edge;
    const int steps = 18;
    const double rise = crown_floor/steps, run = (end-start)/steps;
    const double a = left+(side < 0 ? 0 : .24), b = right-(side > 0 ? 0 : .24);
    for (int i = 0; i < steps; ++i) {
        const double top = base + rise*(i+1), f = start+i*run;
        const double lo = fmin(f,f+run), hi = fmax(f,f+run);
        crown_box(c,a,b,lo,hi,base,top,NULL,CROWN_DECK,0);
        if (c->mesh) {
            hquad(c->mesh,a,b,lo,hi,top,1,crown_wine,0,38);
            const double p[4][3]={{a,top-rise,f},{b,top-rise,f},{b,top-.026,f},{a,top-.026,f}};
            const double lip[4][3]={{a,top-.026,f},{b,top-.026,f},{b,top,f},{a,top,f}};
            quad(c->mesh,p,0,0,-dir,crown_wine,1,22);
            quad(c->mesh,lip,0,0,-dir,crown_gold,0,0);
        }
        for (int s=-1;s<=1;s+=2) if (s != side) {
            const double x = s<0 ? left : right;
            crown_box(c,fmin(x,x-s*.24),fmax(x,x-s*.24),lo,hi,base,top+.74,NULL,CROWN_SOLID,0);
        }
    }
    if (c->mesh) {
        const double y=base+crown_floor;
        const double back[4][3]={{left,base,end},{right,base,end},{right,y,end},{left,y,end}};
        quad(c->mesh,back,0,0,dir,crown_stone,0,30);
    }
    for (int s=-1;s<=1;s+=2) if (s != side) {
        const double x = s<0 ? left : right, u = x-s*.24, y = base+crown_floor;
        if (c->mesh) {
            /* Stone cheeks, walnut panels and a continuous brass cap. */
            const double outer[4][3]={{x,base,start},{x,base,end},{x,y+.37,end},{x,base+.37,start}};
            const double inner[4][3]={{u,base,start},{u,y,end},{u,y+.37,end},{u,base+.37,start}};
            const double cap[4][3]={{x,base+.37,start},{x,y+.37,end},{u,y+.37,end},{u,base+.37,start}};
            quad(c->mesh,outer,s,0,0,crown_stone,0,24);
            quad(c->mesh,inner,-s,0,0,crown_cream,0,18);
            quad(c->mesh,cap,0,1,0,crown_cream,0,14);
            for (int j=0;j<2;++j) {
                const double v=(x+u)*.5, low=j?.84:.36, high=j?.96:.84;
                const double p[4][3]={{v,base+low,start},{v,y+low,end},{v,y+high,end},{v,base+high,start}};
                quad(c->mesh,p,s,0,0,j?crown_gold:crown_wood,0,12);
            }
        }
        for (int j=0;j<2;++j) {
            const double v=(x+u)*.5, z=j?end:start, h=j?y:base;
            crown_box(c,v-.165,v+.165,z-.165,z+.165,h,h+1.04,crown_cream,CROWN_SOLID,0);
            crown_ring(c,v,z,.25,.25,h+1.04,0,0,h+1.23,4,crown_gold,0);
        }
    }
}

static void crown_wing_rooms(Crown *c, int s)
{
    crown_slab(c,s < 0 ? -12 : 6,s < 0 ? -6 : 12,-6,6,0,crown_cream);
    for (int level = 0; level < 3; ++level) {
        const double y = level*crown_floor;
        const CrownOpening passages[] = {{1.62,1.56,0,2.55,OPEN_GAP},{10.15,1.56,0,2.55,OPEN_GAP}};
        crown_wall(c,s*6,6,s*6,-6,y,y+crown_floor,passages,2,1);
        if (level)
            crown_slab(c,s < 0 ? -12 : 6,s < 0 ? -6 : 12,-6,6,y,crown_wood);
        const CrownOpening salon = {3,1.57,0,2.58,OPEN_GAP};
        const double u = s < 0 ? -12 : 6;
        crown_wall(c,u,0,u+6,0,y,y+crown_floor,&salon,1,1);
        for (int d = -1; d <= 1; d += 2) {
            const double x = s*9.15, z = d*2.1;
            if (c->mesh) hquad(c->mesh,x-1.62,x+1.62,z-1.22,z+1.22,y+.015,1,
                               s > 0 ? crown_jade : crown_wine,0,25);
            crown_box(c,x-.96,x+.96,z-.63,z-.12,y,y+.45,crown_jade,CROWN_SOLID,1);
        }
    }
}

static void crown_rooms(Crown *c)
{
    crown_slab(c,-6,6,-6,6,0,crown_cream);
    crown_stairs(c,0);
    if (c->mesh) {
        hquad(c->mesh,-1.82,1.82,-5.96,stair_front,.014,1,crown_wine,0,30);
        hquad(c->mesh,-5.75,5.75,stair_back,5.37,crown_floor+.014,1,crown_wine,0,30);
    }
    for (int s = -1; s <= 1; s += 2) {
        for (int level = 1; level < 3; ++level) {
            const double y = level*crown_floor, edge = level==1 ? 6 : return_edge;
            crown_slab(c,s<0?-edge:stair_edge,s<0?-stair_edge:edge,stair_front,stair_back,y,crown_cream);
            for (int j=0;j<level;++j) {
                const double u = s*(j ? return_edge : stair_edge);
                crown_box(c,u-.055,u+.055,stair_front,stair_back,y,y+.94,NULL,CROWN_SOLID,0);
                if (c->mesh) {
                    const double p[4][3]={{u,y+.79,stair_front},{u,y+.79,stair_back},{u,y+.94,stair_back},{u,y+.94,stair_front}};
                    const double q[4][3]={{u,y-.22,stair_front},{u,y-.22,stair_back},{u,y+.79,stair_back},{u,y+.79,stair_front}};
                    quad(c->mesh,p,s,0,0,crown_gold,0,0);
                    quad(c->mesh,q,s,0,0,crown_wood,0,24);
                }
            }
        }
    }
    for (int level = 1; level < 3; ++level) {
        const double y = level*crown_floor;
        for (int s = -1; s <= 1; s += 2) {
            const double z = s<0 ? stair_front : stair_back;
            crown_slab(c,-6,6,s < 0 ? -6 : z,s < 0 ? z : 6,y,crown_cream);
            if (level==1 && s>0) continue;
            if (level==2 && s>0)
                for (int k=-1;k<=1;k+=2)
                    crown_box(c,k<0?-6:return_edge,k<0?-return_edge:6,z-.06,z+.06,y,y+.94,crown_wood,CROWN_SOLID,0);
            crown_box(c,-stair_edge,stair_edge,z-.06,z+.06,y,y+.89,NULL,CROWN_SOLID,0);
            if (c->mesh) {
                const double edge[4][3]={{-stair_edge,y-.22,z},{stair_edge,y-.22,z},{stair_edge,y,z},{-stair_edge,y,z}};
                quad(c->mesh,edge,0,0,-s,crown_stone,0,14);
                const double p[4][3]={{-2.05,y+.77,z},{2.05,y+.77,z},{2.05,y+.94,z},{-2.05,y+.94,z}};
                quad(c->mesh,p,0,0,s,crown_gold,0,0);
                for (int j = -3; j <= 3; ++j) {
                    const double x = j*.58, q[4][3]={{x-.043,y,z},{x+.043,y,z},{x+.043,y+.77,z},{x-.043,y+.77,z}};
                    quad(c->mesh,q,0,0,s,crown_cream,0,0);
                }
            }
        }
    }
    for (int i = 0; c->mesh && i < 3; ++i) {
        const double r = 1.16-i*.23, y = 6.84+i*.69;
        crown_ring(c,0,0,r,r,y,r,r,y+.09,8,crown_gold,0);
        for (int j = 0; j < 6; ++j) {
            const double x = r*cos(j*1.04719755), z = r*sin(j*1.04719755);
            const double a[4][3]={{x-.07,y+.09,z},{x+.07,y+.09,z},{x,y+.37,z}};
            const double b[4][3]={{x,y+.09,z-.07},{x,y+.09,z+.07},{x,y+.37,z}};
            poly(c->mesh,a,3,0,1,0,crown_cream,0,0);
            poly(c->mesh,b,3,0,1,0,crown_cream,0,0);
        }
    }
    crown_ring(c,0,0,.033,.033,6.78,.033,.033,18.91,4,crown_gold,0);
}

static void crown_balcony(Crown *c)
{
    const double x[] = {-3.1,-3.1,-2.37,2.37,3.1,3.1};
    const double z[] = {6,7.31,8.28,8.28,7.31,6};
    for (int floor = 0; floor < 2; ++floor) {
        const double y = floor*crown_floor;
        if (c->coll) {
            crown_slab(c,-3.1,3.1,6,7.31,y,NULL);
            crown_slab(c,-2.73,2.73,7.31,7.82,y,NULL);
            crown_slab(c,-2.37,2.37,7.82,8.28,y,NULL);
        }
        for (int i = 0; c->mesh && i < 5; ++i) {
            const double p[4][3]={{0,y,6},{x[i],y,z[i]},{x[i+1],y,z[i+1]}};
            const double q[4][3]={{x[i],y-.22,z[i]},{x[i+1],y-.22,z[i+1]},{x[i+1],y,z[i+1]},{x[i],y,z[i]}};
            poly(c->mesh,p,3,0,1,0,crown_cream,0,24);
            quad(c->mesh,q,0,0,1,crown_cream,0,12);
        }
    }
    for (int i = 0; i < 5; ++i) {
        const double dx=x[i+1]-x[i], dz=z[i+1]-z[i], length=sqrt(dx*dx+dz*dz);
        const double y=crown_floor;
        if (c->mesh) {
            const double p[4][3]={{x[i],y+.71,z[i]},{x[i+1],y+.71,z[i+1]},
                                  {x[i+1],y+.91,z[i+1]},{x[i],y+.91,z[i]}};
            quad(c->mesh,p,dz/length,0,-dx/length,crown_gold,0,0);
            for (int j=0; j<(int)(length/.39)+1; ++j) {
                const double t=j*.39/length, X=x[i]+dx*t, Z=z[i]+dz*t;
                const double q[4][3]={{X,y,Z},{X+dx*.09/length,y,Z+dz*.09/length},
                                      {X+dx*.09/length,y+.71,Z+dz*.09/length},{X,y+.71,Z}};
                quad(c->mesh,q,dz/length,0,-dx/length,crown_cream,0,0);
            }
        } else {
            for (int j=0; j<3; ++j) {
                const double a=j/3.0,b=(j+1)/3.0, X=x[i]+dx*a,Z=z[i]+dz*a, U=x[i]+dx*b,V=z[i]+dz*b;
                local_box(c->coll,c->house,fmin(X,U)-.09,fmin(Z,V)-.09,fmax(X,U)+.09,fmax(Z,V)+.09,y,y+.91,
                          MAP_COLL_MOVE,c->owner);
            }
        }
    }
    for (int s = -1; s <= 1; s += 2) {
        crown_ring(c,s*2.3,7.96,.22,.22,0,.17,.17,crown_floor,8,crown_cream,0);
        crown_box(c,s*2.3-.2,s*2.3+.2,7.76,8.16,0,crown_floor,NULL,CROWN_SOLID,0);
    }
}

static void crown_entrance(Crown *c)
{
    const double y = 8.15;
    const int n = c->far ? 4 : 8;
    for (int i = -2; i <= 2; ++i) {
        if (!i) continue;
        const double x = i*2.17;
        crown_ring(c,x,-8.07,.31,.31,.035,.255,.255,y,n,crown_cream,0);
        if (!c->far) crown_ring(c,x,-8.07,.41,.41,y-.26,.41,.41,y,n,crown_gold,0);
        crown_box(c,x-.27,x+.27,-8.34,-7.80,0,y,NULL,CROWN_SOLID,0);
    }
    crown_box(c,-5.16,5.16,-8.57,-5.97,y,y+.64,crown_cream,CROWN_DECK,0);
    const double p[4][3] = {{-5.23,y+.64,-8.62},{5.23,y+.64,-8.62},{0,y+2.88,-8.62}};
    if (c->mesh) {
        poly(c->mesh,p,3,0,0,-1,crown_navy,0,24);
        for (int s = -1; s <= 1; s += 2) {
            const double r[4][3]={{s*5.24,y+.62,-8.65},{0,y+2.90,-8.65},{0,y+2.90,-5.87},{s*5.24,y+.62,-5.87}};
            quad(c->mesh,r,s*.42,.91,0,crown_cream,0,24);
        }
        for (int j = 0; !c->far && j < 16; ++j) {
            const double a = j*.3926991, b = a+.3926991, r = j%2?.24:.52, R = j%2?.52:.24;
            const double sun[4][3]={{0,y+1.37,-8.65},{r*cos(a),y+1.37+r*sin(a),-8.65},
                                      {R*cos(b),y+1.37+R*sin(b),-8.65}};
            poly(c->mesh,sun,3,0,0,-1,crown_gold,0,0);
        }
    }
    crown_box(c,-5.2,5.2,-8.6,-5.95,y+.64,y+1.72,NULL,CROWN_ROOF,0);
    crown_box(c,-2.59,2.59,-8.6,-5.95,y+1.72,y+2.86,NULL,CROWN_ROOF,0);
    if (c->far) return;
    crown_balcony(c);
}

static void crown_steps(Crown *c, double x, double half, double z, int side)
{
    for (int i = 0; i < 3; ++i) {
        const double inner = z + side*i*.4, outer = inner + side*.4;
        const double low = fmin(inner,outer), high = fmax(inner,outer);
        const double a=x-half-i*.13,b=x+half+i*.13,y=-.12*(i+1);
        if (c->coll)
            local_box(c->coll,c->house,a,low,b,high,-.53,y,CROWN_DECK,c->owner);
        else {
            const double p[4][3]={{a,y-.15,outer},{b,y-.15,outer},{b,y,outer},{a,y,outer}};
            quad(c->mesh,p,0,0,side,crown_cream,0,16);
            hquad(c->mesh,a,b,low,high,y,1,crown_cream,0,20);
        }
    }
}

static void crown_build(HEmit *mesh, Bytes *coll, const House *h, uint16_t owner, int lod, int parts)
{
    Crown c = { mesh, coll, h, owner, lod != 0 };
    for (int s = -1; s <= 1; s += 2) {
        for (int level = 0; level < 3; ++level)
            for (int p = -1; p <= 1; ++p) {
                const int part = (p < 0 ? -s : s);
                const int bit = p == 0 ? 1 : part < 0 ? 2 : 4;
                if (parts & bit) crown_front(&c,s,level,p);
            }
        if (parts & (s < 0 ? 2 : 4)) {
            if (!c.far) {
                crown_wall(&c,s*12,-s*2.68,s*12,s*2.68,-.4,crown_top,NULL,0,0);
                crown_wing_rooms(&c,s);
                crown_stairs(&c,s);
                crown_steps(&c,s*7.05,1,-6,-1);
            }
            crown_wing_roof(&c,s);
            crown_tower(&c,s,-4.19);
            crown_tower(&c,s,4.19);
        }
    }
    if (parts & 1) {
        crown_roof(&c);
        crown_entrance(&c);
        if (!c.far) {
            crown_rooms(&c);
            crown_steps(&c,0,4.97,-6,-1);
            crown_steps(&c,0,2.1,8.28,1);
        }
    }
}
