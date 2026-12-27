#ifndef NOPENIUM_ORBIT_MODEL_H
#define NOPENIUM_ORBIT_MODEL_H
#include <stdint.h>

enum { ORBIT_APPS=5 };
enum orbit_mode { ORBIT_COCKPIT, ORBIT_DECK, ORBIT_CONTENT, ORBIT_TASKS, ORBIT_SHELL, ORBIT_REALM };
enum orbit_life { ORBIT_OFF, ORBIT_LIVE, ORBIT_FROZEN, ORBIT_CLOSING };
typedef struct { int left,right; float ratio; } orbit_scene;
typedef struct { int id; float x,y,w,h,angle,depth; } orbit_projection;
typedef struct {
    orbit_scene scenes[ORBIT_APPS];
    unsigned count, selected;
    enum orbit_mode mode, resume;
    int realm;
    float center, velocity, edge, depth, target;
    uint64_t tick;
    unsigned changed;
} orbit_model;

typedef struct { const char *name; int (*start)(void *); int (*stop)(void *);
                 int (*freeze)(void *,int); enum orbit_life (*status)(void *); } orbit_realm_adapter;
extern const orbit_realm_adapter orbit_realms[3];

void orbit_init(orbit_model *);
void orbit_open(orbit_model *,int id);
void orbit_remove(orbit_model *,int id);
void orbit_select(orbit_model *,int direction);
void orbit_show(orbit_model *,enum orbit_mode);
int orbit_tick(orbit_model *,uint64_t ms);
void orbit_pointer_edge(orbit_model *,float normalized);
int orbit_merge(orbit_model *,unsigned keep,unsigned move,int left);
int orbit_detach(orbit_model *,unsigned scene,int right);
int orbit_reorder(orbit_model *,unsigned from,unsigned to);
void orbit_ratio(orbit_model *,float ratio);
orbit_projection orbit_geometry(const orbit_model *,unsigned index,float width,float height);
int orbit_hit(const orbit_model *,float x,float y,float width,float height);
void orbit_map(orbit_projection p,float x,float y,float *u,float *v);

#endif
