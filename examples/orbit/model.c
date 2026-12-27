#include "model.h"
#include <errno.h>
#include <math.h>

static float limit(float v,float min,float max) { return fminf(max,fmaxf(min,v)); }
static int offline(void *context) { (void)context; return -ENOTSUP; }
static int unavailable(void *context,int state) { (void)context; (void)state; return -ENOTSUP; }
static enum orbit_life status(void *context) { (void)context; return ORBIT_OFF; }
const orbit_realm_adapter orbit_realms[3]={
    {.name="Nopenium"},
    {"Android",offline,offline,unavailable,status},
    {"Windows",offline,offline,unavailable,status}
};

void orbit_init(orbit_model *m)
{
    *m=(orbit_model){.mode=ORBIT_COCKPIT,.resume=ORBIT_DECK,.depth=1,.target=1,.changed=1};
}

void orbit_open(orbit_model *m,int id)
{
    if (id<0 || id>=ORBIT_APPS || m->count>=ORBIT_APPS)
        return;
    for (unsigned i=0;i<m->count;++i)
        if (m->scenes[i].left==id || m->scenes[i].right==id)
            return;
    m->scenes[m->count++]=(orbit_scene){id,-1,.5f};
    m->changed=1;
}

static void erase(orbit_model *m,unsigned index)
{
    for (unsigned i=index+1;i<m->count;++i)
        m->scenes[i-1]=m->scenes[i];
    --m->count;
    if (m->selected>index)
        --m->selected;
    if (m->count && m->selected>=m->count)
        m->selected=m->count-1;
    if (!m->count) {
        m->selected=0;
        orbit_show(m,ORBIT_COCKPIT);
    }
    m->changed=1;
}

void orbit_remove(orbit_model *m,int id)
{
    for (unsigned i=0;i<m->count;++i) {
        orbit_scene *s=&m->scenes[i];
        if (s->left==id && s->right<0) { erase(m,i); return; }
        if (s->left==id) { s->left=s->right; s->right=-1; m->changed=1; return; }
        if (s->right==id) { s->right=-1; m->changed=1; return; }
    }
}

void orbit_select(orbit_model *m,int direction)
{
    if (!m->count)
        return;
    int next=(int)m->selected + (direction<0 ? -1 : 1);
    if (next>=0 && next<(int)m->count) {
        m->selected=(unsigned)next;
        m->changed=1;
    }
}

void orbit_show(orbit_model *m,enum orbit_mode mode)
{
    if (mode==ORBIT_CONTENT && !m->count)
        mode=ORBIT_COCKPIT;
    if (m->mode==mode)
        return;
    m->mode=mode;
    m->target=mode==ORBIT_CONTENT?0:1;
    m->edge=0;
    m->changed=1;
}

void orbit_pointer_edge(orbit_model *m,float x)
{
    if (m->mode!=ORBIT_DECK || !isfinite(x))
        return;
    float edge=x<.2f ? (x-.2f)*5 : x>.8f ? (x-.8f)*5 : 0;
    m->edge=copysignf(edge*edge,edge);
}

int orbit_tick(orbit_model *m,uint64_t now)
{
    if (now<m->tick)
        now=m->tick;
    float dt=limit((float)(now-m->tick)/1000,0,.05f);
    m->tick=now;
    float prev=m->center, old=m->depth;
    float end=m->count?(float)(m->count-1):0;
    m->depth+=(m->target-m->depth)*(1-expf(-22*dt));
    if (fabsf(m->depth-m->target)<.003f)
        m->depth=m->target;
    int edge=(m->edge<0 && m->center>0)||(m->edge>0 && m->center<end);
    if (edge || fabsf(m->velocity)>.015f) {
        m->velocity+=(3.1f*(edge?m->edge:0)-m->velocity)*(1-expf(-10*dt));
        m->center=limit(m->center + m->velocity*dt,0,end);
        if (m->center==0 || m->center==end)
            m->velocity=0;
        m->selected=(unsigned)lroundf(m->center);
    } else {
        m->velocity=0;
        m->center+=((float)m->selected-m->center)*(1-expf(-16*dt));
        m->center=limit(m->center,0,end);
        if (fabsf(m->center-m->selected)<.003f)
            m->center=(float)m->selected;
    }
    if (prev!=m->center || old!=m->depth)
        m->changed=1;
    return edge || fabsf(m->velocity)>.015f || m->depth!=m->target || m->center!=m->selected;
}

int orbit_merge(orbit_model *m,unsigned keep,unsigned moving,int left)
{
    if (keep>=m->count || moving>=m->count || keep==moving ||
        m->scenes[keep].right>=0 || m->scenes[moving].right>=0)
        return 0;
    int id=m->scenes[moving].left;
    orbit_scene *scene=&m->scenes[keep];
    if (left) { scene->right=scene->left; scene->left=id; }
    else scene->right=id;
    scene->ratio=.5f;
    erase(m,moving);
    m->selected=keep-(moving<keep);
    return 1;
}

int orbit_detach(orbit_model *m,unsigned index,int right)
{
    if (index>=m->count || m->scenes[index].right<0)
        return 0;
    orbit_scene *s=&m->scenes[index];
    int part=right?s->right:s->left;
    if (!right)
        s->left=s->right;
    s->right=-1;
    orbit_open(m,part);
    m->selected=m->count-1;
    return 1;
}

int orbit_reorder(orbit_model *m,unsigned from,unsigned to)
{
    if (from>=m->count || to>=m->count || from==to)
        return 0;
    orbit_scene scene=m->scenes[from];
    while (from!=to) {
        unsigned next=from<to?from+1:from-1;
        m->scenes[from]=m->scenes[next];
        from=next;
    }
    m->scenes[to]=scene;
    m->selected=to;
    m->changed=1;
    return 1;
}

void orbit_ratio(orbit_model *m,float ratio)
{
    if (!m->count || m->scenes[m->selected].right<0 || !isfinite(ratio))
        return;
    float value=limit(ratio,.3f,.7f);
    if (m->scenes[m->selected].ratio!=value) {
        m->scenes[m->selected].ratio=value;
        m->changed=1;
    }
}

orbit_projection orbit_geometry(const orbit_model *m,unsigned i,float w,float h)
{
    float d=(float)i-m->center, amount=fabsf(d);
    float angle=0;
    if (amount>.015f)
        angle=copysignf(amount>=.4f ? limit(8+3.5f*amount,8,15) : 8*amount/.4f,d);
    float back=m->depth;
    float deck_w=fminf(w*.236f,h*.49f),deck_h=deck_w*.83f;
    return (orbit_projection){(int)i,w*.5f+d*w*.193f*back,h*.5f+(h*.45f-h*.5f+amount*h*.016f)*back,
        w*(1-back)+deck_w*back, h*(1-back)+deck_h*back,angle*back,(70+amount*47)*back};
}

/* Inverse of the yaw + perspective divide, with z measured relative to a
 * fixed 820-pixel focal distance. This keeps hit testing aligned to the card. */
void orbit_map(orbit_projection p,float x,float y,float *u,float *v)
{
    float theta=p.angle*.0174532925199433f, dx=x-p.x;
    float z=820+p.depth;
    float px=dx*z/(820*cosf(theta)+dx*sinf(theta));
    *u=.5f+px/p.w;
    *v=.5f+(y-p.y)*(z-px*sinf(theta))/(820*p.h);
}

int orbit_hit(const orbit_model *m,float x,float y,float width,float height)
{
    if (m->mode==ORBIT_CONTENT)
        return m->count?(int)m->selected:-1;
    int choice=-1;
    float nearest=16;
    for (unsigned i=0;i<m->count;++i) {
        orbit_projection p=orbit_geometry(m,i,width,height);
        float u,v;
        orbit_map(p,x,y,&u,&v);
        if (u>=0 && u<=1 && v>=0 && v<=1 && fabsf((float)i-m->center)<nearest) {
            choice=(int)i;
            nearest=fabsf((float)i-m->center);
        }
    }
    return choice;
}
