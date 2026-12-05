#pragma once
//
// POST /analyze and GET /capabilities - section 4.7.
//
// These supersede GET/PUT /v1/waveforms/{id}/state, which were the walking
// skeleton that proved the S3 path. Section 4.7 is explicit that those are to
// be removed rather than extended once this lands.
//
// M2 scope: source.uri over file://, optional resample_to, one or more
// analyses resolved through the registry, and both Accept modes. Deferred -
// `range` (M3, needs the planner and context_samples), `output.uri` (M5,
// needs presigned URLs), dependency expansion and caching (M3).
//
#include <drogon/HttpController.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "kv_cache.h"
#include "work_pool.h"
#include "registry.h"

class AnalyzeController : public drogon::HttpController<AnalyzeController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(AnalyzeController::analyze, "/analyze", drogon::Post);
    ADD_METHOD_TO(AnalyzeController::capabilities, "/capabilities", drogon::Get);
    ADD_METHOD_TO(AnalyzeController::results, "/results/{1}", drogon::Get);
    ADD_METHOD_TO(AnalyzeController::spectralSlice, "/spectral-slice", drogon::Post);
    ADD_METHOD_TO(AnalyzeController::audio, "/audio", drogon::Post);
    METHOD_LIST_END

    AnalyzeController();

    void analyze(const drogon::HttpRequestPtr &req,
                 std::function<void(const drogon::HttpResponsePtr &)> &&callback);

    void capabilities(const drogon::HttpRequestPtr &req,
                      std::function<void(const drogon::HttpResponsePtr &)> &&callback);

    // 4.2: immutable by construction, so it can carry Cache-Control: immutable
    // and be cached indefinitely by any intermediary. This is also how a
    // multi-layer request gets its layers as Arrow: one stream per layer, one
    // request each, which sidesteps V2.4's open packaging question.
    // 4.3's single-t0 shape: ONE frame centred at t0 - the cursor case.
    // Deliberately NOT on the absolute grid. The golden fixture says why:
    // "the spectrum slice is an instantaneous analysis at an arbitrary sample,
    // NOT a point on a fixed grid, which is why the service needs a slice
    // route taking an exact t plus per-request parameters." Its readings sit
    // at 836.94 and 847.19 ms.
    // The canonical PCM as a RIFF WAV: the samples the analysis ran on,
    // after decoding and any resampling, in a container a browser can read.
    //
    // Here rather than in the orchestrator because this service owns what a
    // waveform file IS. Three containers are in the corpus (C10) and the
    // native Klatt header has no magic of its own; a second implementation of
    // that knowledge anywhere else is one that can drift from the one the
    // analysis uses, and then the waveform on screen and the numbers under it
    // are different signals.
    void audio(const drogon::HttpRequestPtr &req,
               std::function<void(const drogon::HttpResponsePtr &)> &&callback);

    void spectralSlice(const drogon::HttpRequestPtr &req,
                       std::function<void(const drogon::HttpResponsePtr &)> &&callback);

    void results(const drogon::HttpRequestPtr &req,
                 std::function<void(const drogon::HttpResponsePtr &)> &&callback,
                 std::string key);

private:
    xkl::analysis::Registry registry_;

    // Two caches, because they hold different things with different lifetimes.
    //
    // pcm_: decoded and resampled audio, keyed by source digest plus target
    // rate. Section 5 says cache this "aggressively" - it is the most
    // expensive repeated step in interactive use, and measured as nearly all
    // of the 18.8 ms an 18.7 s 44.1 kHz file costs.
    //
    // layers_: Arrow IPC per node key, which is what /results serves.
    // Decode, resample and digest, from cache when possible. Shared by
    // /analyze and /spectral-slice so a cursor scrub and a range request over
    // one file hit the same entry rather than each decoding it.
    // The bodies of the two POST routes. They run on a WORK POOL thread, never
    // on an event loop: everything in them can be slow, including the source
    // digest, which reads the whole file. The public handlers do nothing but
    // admit or refuse.
    void AnalyzeImpl(const drogon::HttpRequestPtr &req,
                     std::function<void(const drogon::HttpResponsePtr &)> callback);
    void AudioImpl(const drogon::HttpRequestPtr &req,
                   std::function<void(const drogon::HttpResponsePtr &)> callback);

    void SpectralSliceImpl(const drogon::HttpRequestPtr &req,
                           std::function<void(const drogon::HttpResponsePtr &)> callback);

    bool LoadPcm(const std::string& path, const std::string& source_sha,
                 int want_rate, std::string* container, int* capture_rate,
                 int* pcm_rate, std::string* resampler, std::string* pcm_sha,
                 std::vector<std::int16_t>* pcm, std::string* error);

    std::unique_ptr<xkl::analysis::InProcessCache> pcm_;
    std::unique_ptr<xkl::analysis::InProcessCache> layers_;

    // DSP never runs on an event loop thread. Section 5, and measured: doing
    // it inline took GET /health from 0.69 ms to 547 ms median under eight
    // concurrent analyses.
    std::unique_ptr<xkl::service::WorkPool> pool_;
};
