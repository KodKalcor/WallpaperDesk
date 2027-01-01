#include "library.h"
#include "events.h"
#include "transfer.h"
#include <stdlib.h>
#include <shlwapi.h>

static bool cancelled(HANDLE event)
{
    return WaitForSingleObject(event,0)==WAIT_OBJECT_0;
}

void wd_dispose(Task *t)
{
    if (!t) return;
    wd_image_free(&t->image);
    wd_catalog_free(&t->catalog);
    wd_lists_free(&t->lists);
    wd_profiles_free(&t->profiles);
    if (t->binding) {
        wd_bindings_free(&t->binding->loaded);
        free(t->binding);
    }
    free(t->list);
    free(t->plan_file);
    free(t);
}

bool wd_submit(Worker *w,Task *job)
{
    if (!job) return false;
    EnterCriticalSection(&w->lock);
    if (job->type==JOB_THUMB || job->type==JOB_MISSING) {
        if (w->last) w->last->next=job;
        else w->first=job;
        w->last=job;
    } else {
        Task **p=&w->first;
        while (*p && (*p)->type!=JOB_THUMB && (*p)->type!=JOB_MISSING) p=&(*p)->next;
        job->next=*p;
        if (!*p) w->last=job;
        *p=job;
    }
    LeaveCriticalSection(&w->lock);
    SetEvent(w->event);
    return true;
}

static HRESULT bindings(WdStore *db,Task *job)
{
    BindingJob *b=job->binding;
    HRESULT hr=S_OK;
    switch (b->op) {
    case EDIT_READ: case EDIT_RETRY: break;
    case EDIT_SAVE:
        hr=b->keys ? wd_key_write(db,&b->key,&job->id) : wd_rule_write(db,&b->rule,&job->id);
        break;
    case EDIT_DELETE: hr=wd_binding_remove(db,job->id,b->keys); break;
    case EDIT_UP: case EDIT_DOWN: hr=wd_rule_move(db,job->id,b->op==EDIT_UP ? -1 : 1); break;
    }
    if (FAILED(hr)) return hr;
    job->status.result=wd_call((WdCommand){.op=b->op==EDIT_READ ? WD_STATUS : WD_BINDINGS},&job->status);
    hr=wd_bindings(db,&b->loaded);
    if (SUCCEEDED(hr)) hr=wd_profiles(db,&job->profiles);
    return hr;
}

static HRESULT layouts(WdStore *db,Task *job)
{
    HRESULT hr=S_OK;
    if (job->type==JOB_PROFILE_SAVE) {
        WdStatus state={};
        hr=wd_call((WdCommand){},&state);
        if (FAILED(hr)) return hr;
        if (state.switching || state.temporary) return WD_E_BUSY;
        for (int i=0;i<state.count;i++) if (state.screen[i].pending) return WD_E_BUSY;
        WdOutput outputs[WD_MAX_OUTPUTS]={};
        int count=wd_outputs(outputs);
        if (count>WD_MAX_OUTPUTS) count=WD_MAX_OUTPUTS;
        if (count!=state.count || job->command.topology!=state.topology) return WD_E_DISPLAY;
        hr=wd_profile_save(db,job->name,outputs,count,&job->id);
    } else if (job->type==JOB_PROFILE_DELETE) hr=wd_profile_delete(db,job->id);
    if (SUCCEEDED(hr)) hr=wd_profiles(db,&job->profiles);
    if (SUCCEEDED(hr)) hr=wd_lists(db,&job->lists);
    if (SUCCEEDED(hr) && job->command.asset.id) {
        job->list=calloc(1,sizeof(*job->list));
        if (!job->list) return E_OUTOFMEMORY;
        if (FAILED(wd_list_load(db,job->command.asset.id,job->list))) job->list->info.id=0;
        else if (job->list->info.trigger==WD_ON_THEME) job->enabled=wd_system_theme()==WD_DARK;
    }
    return hr;
}

static Task *pop(Worker *w)
{
    EnterCriticalSection(&w->lock);
    Task *job=w->first;
    if (job) {
        w->first=job->next;
        if (!w->first) w->last=nullptr;
        job->next=nullptr;
    }
    LeaveCriticalSection(&w->lock);
    return job;
}

static bool check_paths(Worker *w,Task *job)
{
    WdCatalog *list=&job->catalog;
    bool again=false;
    WCHAR *path=malloc(WD_PATH*sizeof(WCHAR));
    if (!path) return false;
    int64_t end=job->id+48;
    while (job->id<list->count && job->id<end) {
        WdItem *item=&list->items[job->id++];
        if (wcslen(item->path)+5>WD_PATH || item->path[1]!=L':' || item->path[2]!=L'\\') {
            item->missing=true;
            continue;
        }
        wcscpy(path,L"\\\\?\\");
        wcscpy(path+4,item->path);
        WIN32_FILE_ATTRIBUTE_DATA data;
        item->missing=!GetFileAttributesExW(path,GetFileExInfoStandard,&data) ||
            (((uint64_t)data.nFileSizeHigh<<32)|data.nFileSizeLow)!=item->stamp.bytes ||
            (((uint64_t)data.ftLastWriteTime.dwHighDateTime<<32)|data.ftLastWriteTime.dwLowDateTime)!=item->stamp.modified;
    }
    if (job->id<list->count && !cancelled(w->cancel)) again=wd_submit(w,job);
    free(path);
    return again;
}

static HRESULT edit_list(WdStore *db,Task *job,HANDLE cancel)
{
    WdPlaylist *list=job->list;
    HRESULT hr=S_OK;
    int64_t id=job->id;
    if (job->type==JOB_LIST_EXPORT) return wd_list_export(db,job->plan_file,list);
    if (job->type==JOB_LIST_IMPORT) {
        WCHAR name[WD_SET_NAME];
        wd_copy(name,WD_SET_NAME,list->info.name);
        hr=wd_list_import(db,job->plan_file,name,list,cancel);
        if (SUCCEEDED(hr)) id=list->info.id;
    } else if (job->type==JOB_LIST_SAVE) {
        hr=wd_list_save(db,list);
        if (SUCCEEDED(hr)) id=list->info.id;
    } else if (job->type==JOB_LIST_RESTORE) {
        hr=wd_list_restore(db,list,job->step,job->id);
        id=list->info.id;
    } else if (job->type==JOB_LIST_DELETE) {
        hr=wd_list_delete(db,list->info.id,list->info.revision);
        if (SUCCEEDED(hr)) id=0;
    }
    if (FAILED(hr)) return hr;
    if (job->type!=JOB_LIST_OPEN) wd_call((WdCommand){.op=WD_LIST_CHANGED},nullptr);
    hr=wd_lists(db,&job->lists);
    if (FAILED(hr)) return hr;
    if (!job->lists.count) {
        *list=(WdPlaylist){};
        return S_OK;
    }
    int64_t selected=job->lists.items[0].id;
    for (unsigned i=0;i<job->lists.count;i++)
        if (job->lists.items[i].id==id) selected=id;
    return wd_list_load(db,selected,list);
}

static DWORD WINAPI worker_thread(void *data)
{
    Worker *w=data;
    HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    WdStore *db=wd_store_open();
    HANDLE events[]={w->cancel,w->event};
    while (!cancelled(w->cancel)) {
        Task *job=pop(w);
        if (!job) {
            WaitForMultipleObjects(WD_LEN(events),events,FALSE,INFINITE);
            continue;
        }
        if (job->type==JOB_STATUS || job->type==JOB_COMMAND) {
            job->result=wd_call(job->command,&job->status);
        } else if (!db) job->result=WD_E_STORE;
        else if (job->type==JOB_BINDINGS) job->result=bindings(db,job);
        else if (job->type>=JOB_LIST_OPEN) job->result=edit_list(db,job,w->cancel);
        else if (job->type>=JOB_PROFILES) job->result=layouts(db,job);
        else if (job->type==JOB_CATALOG) {
            job->result=wd_store_catalog(db,&job->catalog);
        } else if (job->type==JOB_MISSING) {
            if ((unsigned)w->generation!=job->serial) { wd_dispose(job); continue; }
            if (!job->id) job->result=wd_store_catalog(db,&job->catalog);
            if (SUCCEEDED(job->result) && check_paths(w,job)) continue;
        } else if (job->type==JOB_THUMB) {
            job->result=wd_store_poster(db,job->id,&job->image);
        } else if (job->type==JOB_FAVORITE) {
            job->result=wd_store_favorite(db,job->id,job->enabled);
        } else if (job->type==JOB_DELETE) {
            job->result=wd_store_delete(db,job->id);
        }
        if (cancelled(w->cancel) || !PostMessageW(w->owner,UI_TASK,0,(LPARAM)job)) wd_dispose(job);
    }
    wd_store_close(db);
    if (SUCCEEDED(init)) CoUninitialize();
    return 0;
}

bool wd_worker_start(Worker *w,HWND owner)
{
    InitializeCriticalSection(&w->lock);
    w->owner=owner;
    w->cancel=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    w->event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    w->job=wd_job();
    if (w->event && w->cancel && w->job)
        w->thread=CreateThread(nullptr,0,worker_thread,w,0,nullptr);
    return w->thread!=nullptr;
}

void wd_worker_stop(Worker *w)
{
    if (w->cancel) SetEvent(w->cancel);
    if (w->thread) {
        WaitForSingleObject(w->thread,INFINITE);
        CloseHandle(w->thread);
    }
    Task *task;
    while ((task=pop(w))) wd_dispose(task);
    MSG msg;
    while (PeekMessageW(&msg,w->owner,UI_TASK,UI_TASK,PM_REMOVE)) wd_dispose((Task *)msg.lParam);
    if (w->event) CloseHandle(w->event);
    if (w->cancel) CloseHandle(w->cancel);
    if (w->job) CloseHandle(w->job);
    DeleteCriticalSection(&w->lock);
}

static DWORD WINAPI importer(void *data)
{
    Batch *batch=data;
    HRESULT init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    WdStore *db=wd_store_open();
    WdSource *source=calloc(1,sizeof(*source));
    WdPoster *poster=malloc(sizeof(*poster));
    if (!source || !poster || !db) {
        batch->error=!db ? WD_E_STORE : E_OUTOFMEMORY;
        batch->failed=batch->count;
    } else for (int i=0;i<batch->count && !cancelled(batch->stop);i++) {
        *source=(WdSource){};
        HRESULT hr=WD_E_FORMAT;
        if (wd_copy(source->path,WD_PATH,batch->paths[i]) && wd_file_kind(source->path,&source->kind)) {
            HANDLE file;
            hr=wd_source_file(source,&file);
            if (SUCCEEDED(hr)) {
                CloseHandle(file);
                if (!batch->replace && wd_store_lookup(db,&source->stamp,&source->id)==S_OK) hr=WD_E_DUPLICATE;
                else {
                    source->id=0;
                    hr=wd_probe_source(batch->job,source,poster,batch->stop);
                    if (SUCCEEDED(hr)) hr=wd_store_add(db,source,poster,batch->replace);
                }
            }
        }
        if (hr==E_ABORT) break;
        if (SUCCEEDED(hr)) {
            batch->success++;
            batch->latest=source->id;
        } else if (hr==WD_E_DUPLICATE && !batch->replace) {
            batch->duplicates++;
            batch->latest=source->id;
        } else {
            batch->failed++;
            batch->error=hr;
        }
        InterlockedExchange(&batch->progress,i+1);
        PostMessageW(batch->owner,UI_PROGRESS,0,0);
    }
    free(poster);
    free(source);
    wd_store_close(db);
    if (SUCCEEDED(init)) CoUninitialize();
    PostMessageW(batch->owner,UI_IMPORTED,0,0);
    return 0;
}

Batch *wd_import(HWND owner,HANDLE job,WCHAR **paths,int count,int64_t replace)
{
    Batch *batch=calloc(1,sizeof(*batch));
    if (!batch) return nullptr;
    *batch=(Batch){.owner=owner,.job=job,.paths=paths,.count=count,.replace=replace,
                   .stop=CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    if (batch->stop) batch->thread=CreateThread(nullptr,0,importer,batch,0,nullptr);
    if (!batch->thread) {
        if (batch->stop) CloseHandle(batch->stop);
        free(batch);
        return nullptr;
    }
    return batch;
}

void wd_batch_free(Batch *batch)
{
    if (!batch) return;
    SetEvent(batch->stop);
    WaitForSingleObject(batch->thread,INFINITE);
    CloseHandle(batch->thread);
    CloseHandle(batch->stop);
    for (int i=0;i<batch->count;i++) free(batch->paths[i]);
    free(batch->paths);
    free(batch);
}

static int by_name(const void *left,const void *right)
{
    const WdItem *a=*(WdItem *const *)left,*b=*(WdItem *const *)right;
    int result=CompareStringOrdinal(wd_basename(a->path),-1,wd_basename(b->path),-1,TRUE)-CSTR_EQUAL;
    return result ? result : (a->id>b->id)-(a->id<b->id);
}

// File names in the Latin ASCII and Russian alphabets can use the
// ordinal fast path. Preserve the shell comparison for other scripts
// (for example the two lowercase forms of the Greek letter sigma).
static bool basic_text(const WCHAR *text)
{
    for (;*text;text++)
        if (*text>=128 && (*text<L'А' || *text>L'я') && *text!=L'ё' && *text!=L'Ё') return false;
    return true;
}

static bool matches(const WCHAR *name,const WCHAR *query,int length,bool simple)
{
    if (simple && basic_text(name)) return FindStringOrdinal(FIND_FROMSTART,name,-1,query,length,TRUE)>=0;
    return StrStrIW(name,query)!=nullptr;
}

void wd_sort(Library *ui)
{
    ui->count=0;
    ui->active=-1;
    int length=(int)wcslen(ui->query);
    bool simple=length && basic_text(ui->query) && StrStrIW(L"I",L"i")!=nullptr;
    // The catalog owns its items until the next complete reload. Retain a
    // sorted view across search edits without changing descending ID order.
    int n=ui->library.count;
    if (ui->order==1 && !ui->alphabetical && n>1 && n<=65536) {
        WdItem **index=malloc((size_t)n*sizeof(*index));
        if (index) {
            for (int i=0;i<n;i++) index[i]=&ui->library.items[i];
            qsort(index,(size_t)n,sizeof(*index),by_name);
            ui->alphabetical=index;
        }
    }
    WdItem **names=ui->order==1 ? ui->alphabetical : nullptr;
    for (int i=0;i<n;i++) {
        WdItem *item=names ? names[i] : &ui->library.items[i];
        if ((ui->kind && ui->kind!=(int)item->kind+1) || (ui->favorites && !item->favorite)
            || (ui->access==1 && item->missing) || (ui->access==2 && !item->missing)) continue;
        if (length && !matches(wd_basename(item->path),ui->query,length,simple)) continue;
        ui->visible[ui->count++]=item;
    }
    if (ui->order==1 && !names && ui->count>1)
        qsort(ui->visible,(size_t)ui->count,sizeof(*ui->visible),by_name);
    if (ui->order==2) for (int i=0,j=ui->count-1;i<j;i++,j--) {
        WdItem *tmp=ui->visible[i];
        ui->visible[i]=ui->visible[j];
        ui->visible[j]=tmp;
    }
    for (int i=0;i<ui->count;i++) if (ui->visible[i]->id==ui->selected) ui->active=i;
    if (ui->active<0 && ui->count>0) wd_choose(ui,0);
    if (!ui->count) ui->selected=0;
}

WdItem *wd_find_item(Library *ui,int64_t id)
{
    int lo=0,hi=ui->library.count;
    while (lo<hi) {
        int mid=(lo+hi)/2;
        WdItem *item=&ui->library.items[mid];
        if (item->id==id) return item;
        if (item->id>id) lo=mid+1; else hi=mid;
    }
    return nullptr;
}

WdItem *wd_selected(Library *ui)
{
    return ui->active>=0 && ui->active<ui->count ? ui->visible[ui->active] : nullptr;
}

WdScreen *wd_screen(Library *ui)
{
    return ui->index>=0 && ui->index<ui->status.count ? &ui->status.screen[ui->index] : nullptr;
}

void wd_choose(Library *ui,int pos)
{
    if (pos<0 || pos>=ui->count) return;
    ui->active=pos;
    ui->selected=ui->visible[pos]->id;
    WdScreen *s=wd_screen(ui);
    bool same=s && s->asset.id==ui->selected;
    ui->fit=same ? s->asset.fit : WD_COVER;
    ui->matte=same ? s->asset.matte : 0;
}

const WCHAR *wd_title(const WdItem *item,WCHAR *out)
{
    const WCHAR *name=wd_basename(item->path);
    wcsncpy(out,name,WD_TITLE-1);
    out[WD_TITLE-1]=0;
    WCHAR *ext=wcsrchr(out,L'.');
    if (ext && ext!=out) *ext=0;
    return out;
}

Poster *wd_cached(Library *ui,int64_t id)
{
    if (!id) return nullptr;
    Poster *victim=&ui->cache[0];
    for (size_t i=0;i<WD_LEN(ui->cache);i++) {
        Poster *entry=&ui->cache[i];
        if (entry->id==id) { entry->last=++ui->use; return entry; }
        if (entry->last<victim->last) victim=entry;
    }
    Task *t=calloc(1,sizeof(*t));
    if (!t) return nullptr;
    *t=(Task){.type=JOB_THUMB,.id=id,.serial=++ui->serial};
    wd_texture_free(victim->texture);
    *victim=(Poster){.id=id,.last=++ui->use,.serial=t->serial};
    wd_submit(&ui->worker,t);
    return victim;
}
