#include "plan.h"
#include <stdlib.h>
#include <string.h>

static const char *const orders[]={"loop","shuffle","once","daily"};
static const char *const fits[]={"cover","contain","stretch","center"};

int wd_plan_preset(const WdPlan *plan)
{
    if (plan->trigger==WD_ON_THEME) return WD_PRESET_THEME;
    if (plan->trigger==WD_ON_SIGNIN) return WD_PRESET_SIGNIN;
    return (int)plan->mode;
}

bool wd_plan_choose(WdPlan *plan,int preset)
{
    WdOrder mode=wd_preset_order(preset);
    if (mode==WD_ORDER_COUNT) return false;
    plan->mode=mode;
    plan->trigger=preset==WD_PRESET_THEME ? WD_ON_THEME : preset==WD_PRESET_SIGNIN ? WD_ON_SIGNIN : WD_TIMED;
    return true;
}

const char *wd_trigger_line(WdTrigger trigger)
{
    if (trigger==WD_ON_THEME) return "# WallpaperDesk:theme\n";
    if (trigger==WD_ON_SIGNIN) return "# WallpaperDesk:signin\n";
    return "";
}

static int match(const char *text,const char *const *items,int n)
{
    if (text) for (int i=0;i<n;i++) if (!strcmp(text,items[i])) return i;
    return -1;
}

int wd_plan_order(const char *text) { return match(text,orders,WD_ORDER_COUNT); }
int wd_plan_fit(const char *text) { return match(text,fits,WD_FIT_COUNT); }
const char *wd_order_text(WdOrder mode) { return (unsigned)mode<WD_ORDER_COUNT ? orders[mode] : ""; }
const char *wd_fit_text(WdFit fit) { return (unsigned)fit<WD_FIT_COUNT ? fits[fit] : ""; }

int wd_decimal(const char *text,unsigned maximum)
{
    if (!text || !*text || maximum>INT32_MAX) return -1;
    unsigned n=0;
    for (;*text;text++) {
        unsigned digit=(unsigned)(*text-'0');
        if (digit>9 || digit>maximum || n>(maximum-digit)/10) return -1;
        n=n*10+digit;
    }
    return (int)n;
}

int wd_plan_time(const char *text)
{
    if (!text || strlen(text)!=5 || text[2]!=':') return -1;
    char hours[3]={text[0],text[1],0};
    int h=wd_decimal(hours,23),m=wd_decimal(text+3,59);
    return h<0 || m<0 ? -1 : h*60+m;
}

static bool utf8(const char *text)
{
    const unsigned char *p=(const unsigned char *)text;
    while (*p) {
        unsigned head=*p++;
        if (head<0x80) {
            if (head<32 || head==127) return false;
            continue;
        }
        if (head<0xc2 || head>0xf4) return false;
        int n=head<0xe0 ? 1 : head<0xf0 ? 2 : 3;
        if ((head==0xe0 && *p<0xa0) || (head==0xed && *p>=0xa0) ||
            (head==0xf0 && *p<0x90) || (head==0xf4 && *p>=0x90)) return false;
        while (n--) if ((*p++&0xc0)!=0x80) return false;
    }
    return true;
}

bool wd_plan_add(WdPlan *plan,const char *path,unsigned seconds,unsigned minute,WdFit fit)
{
    if (!path || !*path || !utf8(path) || strstr(path,"://") ||
        !wd_deck_add(&plan->deck,seconds,minute,fit)) return false;
    size_t size=strlen(path)+1;
    char *copy=malloc(size);
    if (!copy) {
        plan->deck.count--;
        return false;
    }
    plan->paths[plan->deck.count-1]=memcpy(copy,path,size);
    return true;
}

void wd_plan_release(WdPlan *plan)
{
    for (unsigned i=0;i<plan->deck.count;i++) {
        free(plan->paths[i]);
        plan->paths[i]=nullptr;
    }
    wd_deck_reset(&plan->deck);
    plan->mode=WD_LOOP;
    plan->trigger=WD_TIMED;
}

static char *field(char **line)
{
    char *value=*line;
    if (!value) return nullptr;
    char *tab=strchr(value,'\t');
    if (tab) *tab++=0;
    *line=tab;
    return value;
}

bool wd_plan_parse(WdPlan *plan,char *data)
{
    bool header=false;
    if (!data || plan->deck.count || strlen(data)>WD_PLAN_LIMIT) return false;
    if (!strncmp(data,"\xef\xbb\xbf",3)) data+=3;
    while (*data) {
        char *line=data;
        data+=strcspn(line,"\r\n");
        if (*data) *data++=0;
        if (!*line) continue;
        if (*line=='#') {
            if (header && !plan->deck.count && plan->mode==WD_LOOP) {
                if (!strcmp(line,"# WallpaperDesk:signin")) plan->trigger=WD_ON_SIGNIN;
                if (!strcmp(line,"# WallpaperDesk:theme")) plan->trigger=WD_ON_THEME;
            }
            continue;
        }
        if (!header) {
            if (strcmp(field(&line),"WallpaperDesk/1")) goto invalid;
            int order=wd_plan_order(line);
            if (order<0) goto invalid;
            plan->mode=(WdOrder)order;
            header=true;
        } else {
            int sec=wd_decimal(field(&line),86400);
            int minute=wd_plan_time(field(&line));
            int fit=wd_plan_fit(field(&line));
            if (sec<0 || minute<0 || fit<0 ||
                !wd_plan_add(plan,line,(unsigned)sec,(unsigned)minute,(WdFit)fit)) goto invalid;
        }
    }
    if (header && wd_steps_valid(plan->deck.steps,plan->deck.count,plan->mode)) return true;
invalid:
    wd_plan_release(plan);
    return false;
}
