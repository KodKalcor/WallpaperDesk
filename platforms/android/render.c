#include "core.h"
#include <jni.h>
#include <android/bitmap.h>
#include <android/native_window_jni.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <pthread.h>
#include <stdlib.h>

#define ENTRY(name) Java_io_github_kodkalcor_wallpaperdesk_Native_##name
#define GRAPHICS ((Graphics *)(intptr_t)handle)

typedef struct {
    GLuint texture;
    int width,height;
    WdFit fit;
    bool movie;
    float transform[16];
    WdCadence cadence;
    int64_t last_pts;
} Layer;

typedef struct {
    ANativeWindow *window;
    EGLDisplay display;
    EGLSurface surface;
    EGLContext context;
    GLuint photo,video;
    Layer layer[2];
} Graphics;

// The actual wallpaper and a system preview can coexist in one process.
// EGL_DEFAULT_DISPLAY is shared. Never terminate it under another engine.
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static unsigned references;

static EGLDisplay acquire(void)
{
    pthread_mutex_lock(&lock);
    EGLDisplay display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display && (references || eglInitialize(display,nullptr,nullptr))) references++;
    else display=EGL_NO_DISPLAY;
    pthread_mutex_unlock(&lock);
    return display;
}

static void destroy(Graphics *g)
{
    if (!g) return;
    if (g->display) {
        if (g->context && eglGetCurrentContext()==g->context)
            eglMakeCurrent(g->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        if (g->surface) eglDestroySurface(g->display,g->surface);
        if (g->context) eglDestroyContext(g->display,g->context);
        pthread_mutex_lock(&lock);
        if (!--references) eglTerminate(g->display);
        pthread_mutex_unlock(&lock);
        eglReleaseThread();
    }
    if (g->window) ANativeWindow_release(g->window);
    free(g);
}

static GLuint shader(GLenum kind,const char *text)
{
    GLuint id=glCreateShader(kind);
    if (!id) return 0;
    glShaderSource(id,1,&text,nullptr);
    glCompileShader(id);
    GLint ok=0;
    glGetShaderiv(id,GL_COMPILE_STATUS,&ok);
    if (!ok) { glDeleteShader(id); return 0; }
    return id;
}

static GLuint program(bool video)
{
    static const char *vertex=
        "attribute vec2 pos; attribute vec2 uv; uniform mat4 map;"
        "varying vec2 v; void main(){gl_Position=vec4(pos,0.,1.);"
        "v=(map*vec4(uv,0.,1.)).xy;}";
    static const char *image=
        "precision mediump float; varying vec2 v; uniform sampler2D tex;"
        "void main(){gl_FragColor=vec4(texture2D(tex,v).rgb,1.);}";
    static const char *stream=
        "#extension GL_OES_EGL_image_external : require\n"
        "precision mediump float; varying vec2 v; uniform samplerExternalOES tex;"
        "void main(){gl_FragColor=vec4(texture2D(tex,v).rgb,1.);}";
    GLuint vs=shader(GL_VERTEX_SHADER,vertex),fs=shader(GL_FRAGMENT_SHADER,video ? stream : image);
    GLuint id=vs && fs ? glCreateProgram() : 0;
    if (id) {
        glAttachShader(id,vs);
        glAttachShader(id,fs);
        glBindAttribLocation(id,0,"pos");
        glBindAttribLocation(id,1,"uv");
        glLinkProgram(id);
        GLint ok=0;
        glGetProgramiv(id,GL_LINK_STATUS,&ok);
        if (!ok) { glDeleteProgram(id); id=0; }
    }
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    return id;
}

static GLuint texture(GLenum target)
{
    GLuint name=0;
    glGenTextures(1,&name);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(target,name);
    glTexParameteri(target,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(target,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(target,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(target,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    return name;
}

JNIEXPORT jlong JNICALL ENTRY(surface)(JNIEnv *env,jclass type,jobject window)
{
    (void)type;
    Graphics *g=calloc(1,sizeof(*g));
    if (!g) return 0;
    g->window=ANativeWindow_fromSurface(env,window);
    g->display=acquire();
    if (!g->window || !g->display) goto error;
    EGLConfig config;
    EGLint found=0;
    const EGLint attr[]={EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,
        EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_NONE};
    const EGLint context[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    if (!eglChooseConfig(g->display,attr,&config,1,&found) || !found) goto error;
    g->context=eglCreateContext(g->display,config,EGL_NO_CONTEXT,context);
    if (!g->context) goto error;
    g->surface=eglCreateWindowSurface(g->display,config,g->window,nullptr);
    if (!g->surface || !eglMakeCurrent(g->display,g->surface,g->surface,g->context)) goto error;
    glDisable(GL_DITHER);
    glClearColor(0,0,0,1);
    return (jlong)(intptr_t)g;
error:
    destroy(g);
    return 0;
}

JNIEXPORT void JNICALL ENTRY(release)(JNIEnv *env,jclass type,jlong handle)
{
    (void)env; (void)type;
    destroy(GRAPHICS);
}

static void discard(Layer *l)
{
    if (l->texture) glDeleteTextures(1,&l->texture);
    *l=(Layer){};
}

JNIEXPORT void JNICALL ENTRY(discard)(JNIEnv *env,jclass type,jlong handle,jint slot)
{
    (void)env; (void)type;
    Graphics *g=GRAPHICS;
    if (g && (unsigned)slot<2) discard(&g->layer[slot]);
}

JNIEXPORT jint JNICALL ENTRY(texture)(JNIEnv *env,jclass type,jlong handle,jint slot)
{
    (void)env; (void)type;
    Graphics *g=GRAPHICS;
    if (!g || (unsigned)slot>=2) return 0;
    Layer *l=&g->layer[slot];
    discard(l);
    if (!g->video) g->video=program(true);
    if (!g->video) return 0;
    l->movie=true;
    l->texture=texture(GL_TEXTURE_EXTERNAL_OES);
    return glGetError()==GL_NO_ERROR ? (jint)l->texture : 0;
}

static bool draw(Graphics *g,const Layer *l,int w,int h)
{
    int width=l->width,height=l->height;
    if (!l->texture || width<=0 || height<=0) return false;
    bool movie=l->movie;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(movie ? GL_TEXTURE_EXTERNAL_OES : GL_TEXTURE_2D,l->texture);
    WdBlit r=wd_fit(width,height,w,h,l->fit);
    float left=(float)r.source.x/width,right=(float)(r.source.x+r.source.w)/width;
    float top=(float)r.source.y/height,bottom=(float)(r.source.y+r.source.h)/height;
    if (movie) { top=1-top; bottom=1-bottom; }
    const float positions[]={-1,-1,1,-1,-1,1,1,1};
    const float uv[]={left,bottom,right,bottom,left,top,right,top};
    GLuint id=movie ? g->video : g->photo;
    glUseProgram(id);
    glUniform1i(glGetUniformLocation(id,"tex"),0);
    glUniformMatrix4fv(glGetUniformLocation(id,"map"),1,GL_FALSE,l->transform);
    glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,positions);
    glVertexAttribPointer(1,2,GL_FLOAT,GL_FALSE,0,uv);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glViewport(r.target.x,h-r.target.y-r.target.h,r.target.w,r.target.h);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    return glGetError()==GL_NO_ERROR;
}

// Both layers sample the original GPU textures. Weighted addition on a black
// surface also fades the uncovered letterbox regions without a third pass.
JNIEXPORT jboolean JNICALL ENTRY(render)(JNIEnv *env,jclass type,jlong handle,jint slot,jint weight,
                                        jboolean defer)
{
    (void)env; (void)type;
    Graphics *g=GRAPHICS;
    EGLint w=0,h=0;
    if (!g || (unsigned)slot>=2 || (unsigned)weight>WD_UNITY ||
        !eglQuerySurface(g->display,g->surface,EGL_WIDTH,&w) ||
        !eglQuerySurface(g->display,g->surface,EGL_HEIGHT,&h) || w<=0 || h<=0) return false;
    bool ok;
    if (!weight || weight==WD_UNITY) {
        const Layer *l=&g->layer[weight ? 1-slot : slot];
        if (l->fit==WD_CONTAIN || l->fit==WD_CENTER) glClear(GL_COLOR_BUFFER_BIT);
        ok=draw(g,l,w,h);
    } else {
        GLfloat mix=(GLfloat)weight/WD_UNITY;
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_CONSTANT_ALPHA,GL_ONE,GL_ZERO,GL_ONE);
        glBlendColor(0,0,0,1.0f-mix);
        ok=draw(g,&g->layer[slot],w,h);
        glBlendColor(0,0,0,mix);
        ok=ok && draw(g,&g->layer[1-slot],w,h);
        glDisable(GL_BLEND);
    }
    return ok && (defer || eglSwapBuffers(g->display,g->surface));
}

JNIEXPORT jboolean JNICALL ENTRY(swap)(JNIEnv *env,jclass type,jlong handle)
{
    (void)env; (void)type;
    Graphics *g=GRAPHICS;
    return g && eglSwapBuffers(g->display,g->surface);
}

JNIEXPORT jboolean JNICALL ENTRY(photo)(JNIEnv *env,jclass type,jlong handle,jint slot,jobject bitmap,jint fit)
{
    (void)type;
    Graphics *g=GRAPHICS;
    if (!g || (unsigned)slot>=2 || !bitmap) return false;
    AndroidBitmapInfo info={};
    if (AndroidBitmap_getInfo(env,bitmap,&info)!=ANDROID_BITMAP_RESULT_SUCCESS ||
        !wd_valid_bitmap(info.width,info.height) || info.format!=ANDROID_BITMAP_FORMAT_RGBA_8888 ||
        info.stride<info.width*4u) return false;
    if (!g->photo) g->photo=program(false);
    if (!g->photo) return false;
    Layer *l=&g->layer[slot];
    discard(l);
    void *pixels=nullptr;
    if (AndroidBitmap_lockPixels(env,bitmap,&pixels)!=ANDROID_BITMAP_RESULT_SUCCESS) return false;
    GLuint image=texture(GL_TEXTURE_2D);
    bool tight=info.stride==info.width*4u;
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,(int)info.width,(int)info.height,0,GL_RGBA,GL_UNSIGNED_BYTE,
                 tight ? pixels : nullptr);
    if (!tight) for (unsigned y=0;y<info.height;y++) {
        const uint8_t *row=(const uint8_t *)pixels+(size_t)y*info.stride;
        glTexSubImage2D(GL_TEXTURE_2D,0,0,(int)y,(int)info.width,1,GL_RGBA,GL_UNSIGNED_BYTE,row);
    }
    AndroidBitmap_unlockPixels(env,bitmap);
    if (!image || glGetError()!=GL_NO_ERROR) {
        glDeleteTextures(1,&image);
        return false;
    }
    *l=(Layer){.texture=image,.width=(int)info.width,.height=(int)info.height,.fit=(WdFit)fit,
               .transform={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    return true;
}

// Drain every SurfaceTexture callback. While dissolving, both streams share
// one presentation clock instead of queuing two screen updates per frame.
JNIEXPORT jint JNICALL ENTRY(frame)(JNIEnv *env,jclass type,jlong handle,jint slot,jfloatArray matrix,
                                     jint w,jint h,jint fit,jint fps,jlong ns,jboolean force)
{
    (void)type;
    Graphics *g=GRAPHICS;
    if (!g || (unsigned)slot>=2 || !matrix || (*env)->GetArrayLength(env,matrix)!=16) return -1;
    Layer *l=&g->layer[slot];
    if (!l->movie || !l->texture || w<=0 || h<=0) return -1;
    l->width=w;
    l->height=h;
    l->fit=(WdFit)fit;
    (*env)->GetFloatArrayRegion(env,matrix,0,16,l->transform);
    if ((*env)->ExceptionCheck(env)) return -1;
    int64_t pts=ns>0 ? ns/100 : 0;
    if (force || pts<l->last_pts) l->cadence=(WdCadence){};
    l->last_pts=pts;
    return wd_frame_due(pts,fps,&l->cadence) || !pts || force ? 1 : 0;
}
