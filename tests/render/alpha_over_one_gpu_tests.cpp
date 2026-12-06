// SPDX-License-Identifier: MIT
// Two blends by the source alpha as the GS gives them. Hidden video-only window.
// - As above 0x80 (Renderer::setGsArithmetic): a GS blend (Cs - Cd) x As + Cd (ALPHA 0x44) of Cs 127 at As 0xC0 (1.5)
//   over a grey of 64 gives 158 on the GS; the GPU's blender holds alpha to 1.0 (127). Blended in the shader with GS
//   arithmetic on.
// - Material::alphaWeightedFilter: a texture of a white texel (alpha 0x80) beside a clear black one, sampled
//   halfway between them and alpha-blended over black. Filtered as they are: colour 0.5 x alpha 0.5, a quarter (64);
//   weighted, the white texel's colour at alpha 0.5, a half (127): what the GS gives where it reads the texels whole.
#include "bozo/render/gl.h"
#include "bozo/render/renderer.h"
#include "bozo/render/texture.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>
using namespace bozo::render;
int main()
{
    if (!SDL_Init(SDL_INIT_VIDEO))
        return 1;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    auto *window = SDL_CreateWindow("Bozo alpha over one tests", 64, 48, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!window)
        return 1;
    const auto context = SDL_GL_CreateContext(window);
    if (!context || !gl::load([](const char *s) { return reinterpret_cast<void *>(SDL_GL_GetProcAddress(s)); }))
        return 1;
    auto &r = Renderer::instance();
    r.setEnabled(true);
    r.setPresentsAlone(true);
    r.setClearColour(0);
    const Screen screen{0, 0, 64, 48};
    const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    Material plain;
    plain.textured = false;
    plain.depthTest = false;
    plain.depthWrite = false;
    plain.blend = Material::Blend::Opaque;
    Material gsAlpha = plain; // ALPHA 0x44: (Cs - Cd) x As + Cd
    gsAlpha.gsBlend = true;
    gsAlpha.blendA = 0;
    gsAlpha.blendB = 1;
    gsAlpha.blendC = 0;
    gsAlpha.blendD = 1;
    Material textured = plain;
    textured.textured = true;
    textured.blend = Material::Blend::Alpha;
    textured.tex0 = 0x5eedu;
    textured.clampU = textured.clampV = true;
    auto edge = std::make_shared<Texture>();
    edge->width = 2;
    edge->height = 1;
    edge->rgba = {0x80ffffffu, 0x00000000u}; // white, alpha 0x80 (1.0); black, clear
    edge->key = 0x5eedu;
    edge->version = 1;
    std::shared_ptr<const Texture> texture = edge;
    // The whole screen at one place of the texture (u, v): the texel boundary at u 0.5.
    const auto quad = [&](const Material &m, uint32_t colour, const std::shared_ptr<const Texture> &t) {
        const float xy[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
        Vertex v[6];
        for (unsigned i = 0; i < 6; ++i)
        {
            v[i].x = xy[i][0] * 64;
            v[i].y = xy[i][1] * 48;
            v[i].u = 0.5f;
            v[i].v = 0.5f;
            v[i].rgba = colour;
        }
        if (t)
            r.draw(m, id, v, 6, t);
        else
            r.draw(m, id, v, 6);
    };
    const auto read = [&](const auto &draws) {
        r.beginFrame(screen);
        draws();
        r.endFrame();
        std::vector<uint32_t> rgba;
        std::atomic<bool> done{false}, ok{false};
        std::thread reader([&] {
            ok = r.readPicture(0, 0, 64, 48, 4, 2, rgba, 2000);
            done = true;
        });
        for (int presents = 0; !done && presents < 400; ++presents)
        {
            gl::api().Viewport(0, 0, 64, 48);
            r.present(0, 0, 64, 48);
            SDL_GL_SwapWindow(window);
            SDL_Delay(5);
        }
        reader.join();
        return ok && !rgba.empty() ? static_cast<int>(rgba[0] & 0xffu) : -1;
    };
    // Grey 64 (0x20), then Cs 0x40 (127) at As 0xC0.
    const auto overOne = [&] {
        quad(plain, 0x80202020u, nullptr);
        quad(gsAlpha, 0xc0404040u, nullptr);
    };
    const auto halfway = [&] {
        quad(plain, 0x80000000u, nullptr);
        quad(textured, 0x80808080u, texture);
    };
    unsigned failures = 0;
    read(overOne); // the first read waits for a present that shows a frame: one before it
    r.setGsArithmetic(false);
    const int held = read(overOne);
    r.setGsArithmetic(true);
    const int gs = read(overOne);
    r.setGsArithmetic(false);
    const int straight = read(halfway);
    textured.alphaWeightedFilter = true;
    const int weighted = read(halfway);
    if (held < 0 || gs < 0 || straight < 0 || weighted < 0)
    {
        std::printf("FAIL no picture read back (%d, %d, %d, %d)\n", held, gs, straight, weighted);
        ++failures;
    }
    else
    {
        if (held > 130)
        {
            std::printf("FAIL alpha held to 1.0 without GS arithmetic: %d (127 to 128 expected)\n", held);
            ++failures;
        }
        if (gs < 155 || gs > 160)
        {
            std::printf("FAIL As 0xC0 with GS arithmetic: %d (158 expected)\n", gs);
            ++failures;
        }
        if (straight > 70)
        {
            std::printf("FAIL filtered as they are: %d (64 expected)\n", straight);
            ++failures;
        }
        if (weighted < 124 || weighted > 129)
        {
            std::printf("FAIL alpha-weighted: %d (127 expected)\n", weighted);
            ++failures;
        }
    }
    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    if (failures)
        std::printf("%u failures\n", failures);
    else
        std::printf("alpha over one: ok (held %d, GS %d; halfway %d, weighted %d)\n", held, gs, straight, weighted);
    return failures ? 1 : 0;
}
