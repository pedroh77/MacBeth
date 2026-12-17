// Use the same camera, fill and resolve code for both revisions. Run via scene_ab.py.
#define main scene_fixture_main
#include "scenefx_perf_test.m"
#undef main
#include <CommonCrypto/CommonDigest.h>

__attribute__((weak)) void fnv_scene_fx_prepare(void *dev, unsigned ms) { (void)dev; (void)ms; }

static void digest(Target *t, char *hex) {
    unsigned char hash[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256(t->readback, t->w * t->h * 4, hash);
    for (unsigned i = 0; i < sizeof hash; ++i) sprintf(hex + 2*i, "%02x", hash[i]);
}

static void matrix(id<MTLDevice> dev, id<MTLCommandQueue> q) {
    Case cases[] = {
        {"ao", {.gtao=2}}, {"sscs", {.contact_shadows=1}},
        {"pair", {.gtao=1,.contact_shadows=1}}, {"all", {.gtao=2,.contact_shadows=1,
            .godrays=1,.tonemap=2,.dof=1,.bloom=1}}, {"debug", {.gtao=2,.debug_mode=1}},
        {"bloom", {.bloom=1}}, {"tonemap", {.tonemap=1}}, {"off", {0}},
    };
    for (unsigned c=0; c<sizeof cases/sizeof *cases; ++c)
    for (int srgb=0; srgb<2; ++srgb)
    for (unsigned ms=1; ms<=4; ms*=2)
    for (unsigned sun=0; sun<=1; ++sun) @autoreleasepool {
        if (![dev supportsTextureSampleCount:ms]) continue;
        uint32_t w=sun?961:960, h=sun?541:540;
        sun_enable(sun);
        fnv_graphics_set_scene_fx(&cases[c].cfg);
        Mtld3dSceneHookInfo info;
        make_info(&info,w,h);
        Target t=target_new(dev,w,h,srgb?MTLPixelFormatBGRA8Unorm_sRGB:MTLPixelFormatBGRA8Unorm,ms);
        if (!t.color || !t.depth || (ms>1 && !t.mirror) || run_frame(dev,q,&t,&info,1,0)) exit(3);
        read_color(q,&t);
        char hash[65];
        digest(&t,hash);
        printf("%s-%d-%u-%u,-1,0,0,0,%s\n",cases[c].name,srgb,ms,sun,hash);
        target_free(&t);
    }
}

static void bench(id<MTLDevice> dev,id<MTLCommandQueue> q,int scene) {
    uint32_t w=2176,h=1360;
    FNVSceneFXConfig cfg={.gtao=2,.bloom=1,.contact_shadows=1};
    fnv_graphics_set_scene_fx(&cfg);
    Mtld3dSceneHookInfo info;
    make_info(&info,w,h);
    Target t=target_new(dev,w,h,MTLPixelFormatBGRA8Unorm,1);
    fill_color(t.upload,w,h);
    float *depth=malloc(w*h*sizeof(float));
    fill_depth(depth,w,h);
    if (scene==1) {
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++)
            depth[y*w+x]=depth_meters_to_d24(2+0.016f*(h-y)+0.07f*(((x/31)*17+(y/23)*13)%21)+0.006f*(x%17));
    }
    MTLRegion rect=MTLRegionMake2D(0,0,w,h);
    [t.depth replaceRegion:rect mipmapLevel:0 withBytes:depth bytesPerRow:w*4];
    if (scene==2) {
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++)
            depth[y*w+x]=((x>w/3 && x<4*w/5 && y>3*h/4) || x==y+137)?0.82f:1.0f;
        [t.fp replaceRegion:rect mipmapLevel:0 withBytes:depth bytesPerRow:w*4];
    }
    free(depth);
    double begin=now_ms();
    fnv_scene_fx_prepare((__bridge void *)dev,1);
    double prep=now_ms()-begin;
    const char *names[]={"exterior","dense","fp"};
    for (int i=0;i<60;i++) @autoreleasepool {
        sun_enable(i<4 || i>=8);
        [t.color replaceRegion:rect mipmapLevel:0 withBytes:t.upload bytesPerRow:w*4];
        id<MTLCommandBuffer> cb=[q commandBuffer];
        double start=now_ms();
        fnv_mtld3d_scene_hook((__bridge void*)dev,(__bridge void*)cb,(__bridge void*)t.color,
            (__bridge void*)t.depth,scene==2?(__bridge void*)t.fp:NULL,&info,NULL);
        double cpu=now_ms()-start;
        [cb commit];
        [cb waitUntilCompleted];
        if (cb.error || cb.GPUEndTime<=cb.GPUStartTime) exit(4);
        char hash[65]="";
        if (i==0 || i==4 || i==59) { read_color(q,&t); digest(&t,hash); }
        printf("%s,%d,%.5f,%.5f,%.5f,%s\n",names[scene],i,prep,cpu,(cb.GPUEndTime-cb.GPUStartTime)*1000,hash);
    }
    target_free(&t);
}

int main(int argc,char **argv) {
    @autoreleasepool {
        id<MTLDevice> dev=MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> q=[dev newCommandQueue];
        if (!q) return 77;
        for (int i=0;i<3;i++) bench(dev,q,i);
        if (argc==1) matrix(dev,q);
        fnv_scene_fx_reset();
    }
}
