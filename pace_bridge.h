// The game's side of the link to pace_helper.exe. Copyright (c) 2026 Venix.
// Everything may be called before pfg_start and after pfg_stop; from the render thread unless said.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>

// Start and stop
int pfg_start(ID3D11Device *dev, ID3D11DeviceContext *ctx, HWND game_window, UINT w, UINT h, DXGI_FORMAT back_buffer_format,
              const wchar_t *helper_exe, const wchar_t *log_dir, uint32_t generate, void (*log)(const char *fmt, ...));   // 1 on, 0 off
void pfg_stop(void);
int pfg_restart(void);       // a new helper in place of a running or lost one: 1 done, 0 not possible, -1 it did not start (off now)
int pfg_can_restart(void);
int pfg_running(void);        // running and the helper alive
int pfg_helper_lost(void);   // was running and the helper is gone

// Each frame, in this order
void pfg_input_mark(void);   // the game reads its input now; any thread
void pfg_set_upscaling(int on, UINT render_w, UINT render_h);   // upscaling from the next frame; off: render size = output size
void pfg_next_jitter(float *x, float *y);             // picks this frame's jitter: render pixels, x right, y down
void pfg_jitter_ahead(int d, float *x, float *y);   // what it is d frames from now; changes nothing
void pfg_use_jitter(float x, float y);           // replaces this frame's
void pfg_set_camera(const double vp[16]);           // this frame's view-projection in double, before pfg_take_scene*
void pfg_set_depth_range(float from, float to);  // the part of the depth buffer the world is drawn into (its viewport), until changed; 0..1 at first
void pfg_depth_range(float *from, float *to);
void pfg_take_scene(ID3D11Resource *backbuffer, ID3D11Resource *depth, const float vp[16]);   // the back buffer is the input
void pfg_take_scene_from(ID3D11Resource *input, ID3D11Resource *backbuffer, ID3D11Resource *depth, const float vp[16]);   // right before the UI
void pfg_hand_over(ID3D11Resource *backbuffer);    // hands the frame over; returns when the game should start the next one

// The mod's own passes. The pass runs inside pfg_take_scene*, draws moving objects into pfg_motion_texture and may give the layers
void pfg_set_passes(int (*pass)(ID3D11Resource *depth, float jx, float jy));
ID3D11Texture2D *pfg_motion_texture(void);
ID3D11Texture2D *pfg_scene_texture(void);              // what the upscaler gets
ID3D11UnorderedAccessView *pfg_depth_target(void);
ID3D11ShaderResourceView *pfg_scene_depth(void);       // the game's depth of this frame as it is, for the pass; NULL: none
void pfg_weapon_layer(ID3D11ShaderResourceView *render_colour, ID3D11ShaderResourceView *render_depth, ID3D11ShaderResourceView *out_colour, ID3D11ShaderResourceView *out_depth);
void pfg_scope_layer(ID3D11ShaderResourceView *white_render, ID3D11ShaderResourceView *black_render, ID3D11ShaderResourceView *white_out, ID3D11ShaderResourceView *black_out);

// Settings
void pfg_set_scope_outline(int m);          // how much around a scope's lines is filled: 0 most, 1 lines and halos, 2 lines
void pfg_set_sharpness(float s);        // 0 off .. 1
void pfg_set_generated(uint32_t n);            // generated frames per real one, never more than the helper can
unsigned pfg_most_generated(void);
void pfg_set_vsync(int on);
void pfg_set_shown_limit(uint32_t us);  // shortest time between two shown frames
void pfg_set_base_cap(float ms);        // the game's own frame time at least, 0 none
void pfg_set_short_queue(int on);       // on at first; also switches the just-in-time start
void pfg_set_steady(int on);            // even pacing

// Figures
void pfg_pacing_stats(double *work, double *shown, double *vary);   // the last logged window: frame time, hand-over interval, its change; ms
// The frame before the last, ms: from its start until the game's GPU had done it; the part of that after the game's own work,
// without the upscaler's; how long the game did nothing; since the one before it. 0: not known (yet, no scene, Short queue off)
int pfg_frame_load(double *busy, double *after, double *wait, double *every);
void pfg_set_upscaler(unsigned which);   // 0 FSR, 1 XeSS; from the next helper on. FSR takes over for one that cannot run
const wchar_t *pfg_upscaler_name(void);  // the one in use
void pfg_set_generator(unsigned which);  // 0 AMD's DLL or NoExcuse's in its place, 1 XeSS; likewise
void pfg_set_vulkan(const wchar_t *exe); // the helper that shows with Vulkan, NULL: the usual one with Direct3D 12; from the next helper on.
                                         // Not started or lost, the usual one takes over and stays
int pfg_vulkan(void);                    // it is the one that runs, or is being started
int pfg_generation_left_out(void);       // it was off when the helper started: turning it on needs a new one
void pfg_expect_size(UINT w, UINT h);    // the largest render size the next helper makes room for, 0 the output size
int pfg_outgrown(void);                  // the game has rendered larger than that for a while: a new helper is needed
unsigned pfg_generator(void);            // the one in use; with no helper the one asked for
unsigned pfg_upscales(void), pfg_generates(void);   // 2 while active (the second: and the helper can generate), else 0
unsigned pfg_frames_made(void), pfg_frames_shown(void), pfg_late_frames(void);
double pfg_input_latency_ms(void);      // 0 unknown
double pfg_refresh(void);               // Hz of the screen the game is on, 0 unknown
double pfg_screen_rate(HWND window);    // the same for any window, also before pfg_start
const wchar_t *pfg_card_name(void);
void pfg_own_time(double *hudless_ms, double *present_ms, double *of_it_waiting_ms, unsigned *frames);   // sums since the last call
void pfg_queue_waits(unsigned *queued, unsigned *frames);   // GPU waits for the helper's reading / frames, since the last call

// Tools
void pfg_multiply(const double a[16], const double b[16], double out[16]);
int pfg_invert(const double m[16], double out[16]);    // 0: it has no inverse
void pfg_near_eye(const double *vp, const double *prev, float *vp_out, float *prev_out);   // both relative to vp's eye
void *pfg_system_entry(void **vtable, size_t slot);   // what a system DLL's vtable slot held before anyone hooked it, or NULL
void *pfg_if_clean(void *fn);                        // fn if its first bytes are those of its DLL's file, else NULL
IDXGISwapChain *pfg_plain_frame(ID3D11Resource *src, HRESULT(STDMETHODCALLTYPE *create)(IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **));
void pfg_plain_close(void);          // with the bridge off: src in a swapchain of ours on the game's window, for the caller to present; NULL: not this frame

void pace_engine_swap(void);            // the mod's: called while no helper runs, before each is started
