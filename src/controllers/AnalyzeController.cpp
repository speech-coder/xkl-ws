#include "AnalyzeController.h"

#include <drogon/drogon.h>
#include <json/json.h>

#include <cstdint>
#include <algorithm>
#include <cstring>
#include <thread>
#include <memory>
#include <string>
#include <vector>

#include "arrow_sink.h"
#include "audio_decode.h"
#include "digest.h"
#include "resample.h"
#include "analyzers/xkl_spectrum.h"
#include "planner.h"
#include "span.h"

using namespace drogon;

namespace {

// C13. Separates scalar tracks (f0 + energy + zcr over 10 s is about 12 KB)
// from spectrograms (wideband 10 s is about 2.6 MB quantized). Anywhere
// between the two works, so it is not a delicate number. Moves to config with
// the rest of `limits`.
constexpr std::size_t kInlineBytesLimit = 1u << 20;   // 1 MiB

constexpr const char* kArrowStream = "application/vnd.apache.arrow.stream";

HttpResponsePtr Fail(HttpStatusCode code, const std::string& message,
                     const std::string& detail = "") {
    Json::Value j;
    j["error"] = message;
    if (!detail.empty()) j["detail"] = detail;
    auto resp = HttpResponse::newHttpJsonResponse(j);
    resp->setStatusCode(code);
    return resp;
}

// A 16-bit mono RIFF/WAVE file around little-endian PCM.
//
// Written here rather than reached for from a library because it is forty
// bytes of header and the alternative is a dependency that would also decode,
// resample and convert - three things this service already does its own way.
HttpResponsePtr WavResponse(const std::vector<std::int16_t>& pcm, int rate,
                            const std::string& container, int capture_rate,
                            const std::string& resampler,
                            const std::string& pcm_sha) {
    const std::uint32_t data_bytes =
        static_cast<std::uint32_t>(pcm.size() * sizeof(std::int16_t));
    const std::uint16_t channels = 1, bits = 16;
    const std::uint32_t byte_rate = static_cast<std::uint32_t>(rate) * channels * bits / 8;
    const std::uint16_t block_align = channels * bits / 8;

    std::string out;
    out.reserve(44 + data_bytes);
    auto u32 = [&out](std::uint32_t v) {
        out.push_back(static_cast<char>(v & 0xff));
        out.push_back(static_cast<char>((v >> 8) & 0xff));
        out.push_back(static_cast<char>((v >> 16) & 0xff));
        out.push_back(static_cast<char>((v >> 24) & 0xff));
    };
    auto u16 = [&out](std::uint16_t v) {
        out.push_back(static_cast<char>(v & 0xff));
        out.push_back(static_cast<char>((v >> 8) & 0xff));
    };

    out += "RIFF";  u32(36 + data_bytes);
    out += "WAVE";
    out += "fmt ";  u32(16); u16(1); u16(channels);
    u32(static_cast<std::uint32_t>(rate)); u32(byte_rate);
    u16(block_align); u16(bits);
    out += "data";  u32(data_bytes);

    // int16 little-endian, written byte by byte rather than memcpy'd, so the
    // output does not depend on this machine's endianness.
    for (std::int16_t v : pcm) {
        const std::uint16_t u = static_cast<std::uint16_t>(v);
        out.push_back(static_cast<char>(u & 0xff));
        out.push_back(static_cast<char>((u >> 8) & 0xff));
    }

    auto resp = HttpResponse::newHttpResponse();
    resp->setStatusCode(k200OK);
    resp->setContentTypeString("audio/wav");
    resp->setBody(std::move(out));
    // What was served, so a puzzling waveform can be traced without guessing.
    resp->addHeader("X-Xkl-Container", container);
    resp->addHeader("X-Xkl-Capture-Rate", std::to_string(capture_rate));
    resp->addHeader("X-Xkl-Pcm-Rate", std::to_string(rate));
    resp->addHeader("X-Xkl-Resampler", resampler);
    resp->addHeader("X-Xkl-Pcm-Sha256", pcm_sha);
    return resp;
}

// C15: file:// is loopback-only, and the peer is checked BEFORE the path is
// resolved. The two guards defend against different things - who is asking
// versus what they can reach - so path confinement applies on top of this, not
// instead of it.
bool PeerIsLoopback(const HttpRequestPtr& req) {
    const auto& peer = req->peerAddr();
    const std::string ip = peer.toIp();
    return ip == "127.0.0.1" || ip == "::1" ||
           ip.rfind("127.", 0) == 0 || ip == "::ffff:127.0.0.1";
}

// Only file:// for now. http(s):// and s3:// arrive with UriReader, which
// carries the SSRF defences section 5 requires - so accepting them here first
// would be accepting them without those defences.
bool PathFromFileUri(const std::string& uri, std::string* path,
                     std::string* error) {
    static const std::string kPrefix = "file://";
    if (uri.rfind(kPrefix, 0) != 0) {
        *error = "only file:// is supported at this milestone; got: " + uri;
        return false;
    }
    *path = uri.substr(kPrefix.size());
    if (path->empty()) { *error = "empty path in source.uri"; return false; }
    if (path->find("..") != std::string::npos) {
        *error = "source.uri must not contain ..";
        return false;
    }
    return true;
}

}  // namespace

AnalyzeController::AnalyzeController() {
    xkl::analysis::RegisterBuiltinAnalyzers(registry_);
    // Budgets and TTL move to config with the rest of `limits`. PCM gets the
    // larger share because it is both bigger and more expensive to rebuild.
    pcm_    = std::make_unique<xkl::analysis::InProcessCache>(
                  512u << 20, 900, 16);   // 512 MiB, 15 min
    layers_ = std::make_unique<xkl::analysis::InProcessCache>(
                  128u << 20, 900, 16);   // 128 MiB, 15 min

    // Workers ~ cores, so the DSP can actually use the machine; the queue is
    // bounded so overload is refused rather than absorbed. Both move to
    // config with the rest of `limits`.
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    unsigned threads = cores;
    unsigned depth   = 0;

    // Config is read here rather than baked in, because the useful values
    // differ per deployment - and because a small queue is how the 503 path
    // gets exercised end to end rather than only in the unit test.
    const auto& custom = drogon::app().getCustomConfig();
    if (custom.isMember("limits")) {
        const auto& lim = custom["limits"];
        if (lim.isMember("work_pool_threads") &&
            lim["work_pool_threads"].asUInt() > 0)
            threads = lim["work_pool_threads"].asUInt();
        if (lim.isMember("queue_depth") && lim["queue_depth"].asUInt() > 0)
            depth = lim["queue_depth"].asUInt();
    }
    if (depth == 0) depth = threads * 4;

    LOG_INFO << "work pool: " << threads << " threads, queue depth " << depth;
    pool_ = std::make_unique<xkl::service::WorkPool>(threads, depth);
}


bool AnalyzeController::LoadPcm(const std::string& path,
                                const std::string& source_sha, int want_rate,
                                std::string* container, int* capture_rate,
                                int* pcm_rate, std::string* resampler,
                                std::string* pcm_sha,
                                std::vector<std::int16_t>* pcm,
                                std::string* error) {
    // Keyed by what determines the result: the source bytes and the target
    // rate. Never the path or mtime - two names for one content must hit the
    // same entry, and changed content must miss.
    const std::string key = "pcm:" + source_sha + ":" + std::to_string(want_rate);

    std::string cached;
    if (pcm_->Get(key, &cached)) {
        // "container\ncapture\nrate\nresampler\npcm_sha\n" then samples.
        std::size_t pos = 0;
        auto field = [&] {
            const std::size_t nl = cached.find('\n', pos);
            std::string f = cached.substr(pos, nl - pos);
            pos = nl + 1;
            return f;
        };
        *container     = field();
        *capture_rate  = std::stoi(field());
        *pcm_rate      = std::stoi(field());
        *resampler     = field();
        *pcm_sha       = field();
        const std::size_t nbytes = cached.size() - pos;
        pcm->resize(nbytes / sizeof(std::int16_t));
        std::memcpy(pcm->data(), cached.data() + pos, nbytes);
        return true;
    }

    const xkl::io::DecodeResult d = xkl::io::DecodeFile(path);
    if (!d.ok) { *error = d.error; return false; }

    const int target = (want_rate > 0) ? want_rate : d.sample_rate_hz;
    const xkl::io::ResampleResult rs = xkl::io::Resample(
        d.samples.data(), d.frames, d.sample_rate_hz, target);
    if (!rs.ok) { *error = rs.error; return false; }

    *container    = xkl::io::ContainerName(d.container);
    *capture_rate = d.sample_rate_hz;
    *pcm_rate     = rs.rate_hz;
    *resampler    = rs.resampler;
    *pcm          = rs.samples;
    // Carried in the cache rather than recomputed on every hit: it is derived
    // entirely from bytes the cache already holds.
    *pcm_sha      = xkl::io::Sha256Bytes(
        pcm->data(), pcm->size() * sizeof(std::int16_t));

    std::string blob = *container + "\n" + std::to_string(*capture_rate) +
                       "\n" + std::to_string(*pcm_rate) + "\n" + *resampler +
                       "\n" + *pcm_sha + "\n";
    blob.append(reinterpret_cast<const char*>(pcm->data()),
                pcm->size() * sizeof(std::int16_t));
    pcm_->Put(key, std::move(blob));
    return true;
}

void AnalyzeController::SpectralSliceImpl(
    const HttpRequestPtr &req,
    std::function<void(const HttpResponsePtr &)> callback)
{
    const auto body = req->getJsonObject();
    if (body == nullptr) {
        callback(Fail(k400BadRequest, "body must be JSON"));
        return;
    }
    const Json::Value& env = *body;

    if (!env.isMember("source") || !env["source"].isMember("uri")) {
        callback(Fail(k400BadRequest, "source.uri is required"));
        return;
    }
    const std::string uri = env["source"]["uri"].asString();
    if (uri.rfind("file://", 0) == 0 && !PeerIsLoopback(req)) {
        callback(Fail(k403Forbidden, "file:// is permitted from loopback only",
                      "peer " + req->peerAddr().toIp()));
        return;
    }
    std::string path, err;
    if (!PathFromFileUri(uri, &path, &err)) {
        callback(Fail(k400BadRequest, "unsupported source.uri", err));
        return;
    }

    if (!env.isMember("t0_ms") || !env["t0_ms"].isNumeric()) {
        callback(Fail(k400BadRequest, "t0_ms is required",
                      "the slice is one frame centred at an exact time, not a "
                      "range (4.3)"));
        return;
    }
    const double t0_ms = env["t0_ms"].asDouble();
    const double window_ms =
        env.isMember("window_ms") && env["window_ms"].isNumeric()
            ? env["window_ms"].asDouble() : 25.6;

    xkl::analysis::Representation rep = xkl::analysis::Representation::Smoothed;
    // Rejected rather than clamped, as everywhere else: a substituted order
    // returns an envelope that answers a question nobody asked, and nothing in
    // the response would record the substitution. The bounds are the original
    // application's own parameter table, not a guess.
    int lpc_coefficients = xkl::analysis::kLpcCoefficientsDefault;
    if (env.isMember("lpc_coefficients")) {
        if (!env["lpc_coefficients"].isInt()) {
            callback(Fail(k400BadRequest, "lpc_coefficients must be an integer",
                          "expected an integer in [" +
                          std::to_string(xkl::analysis::kLpcCoefficientsMin) + ", " +
                          std::to_string(xkl::analysis::kLpcCoefficientsMax) + "]"));
            return;
        }
        lpc_coefficients = env["lpc_coefficients"].asInt();
        if (lpc_coefficients < xkl::analysis::kLpcCoefficientsMin ||
            lpc_coefficients > xkl::analysis::kLpcCoefficientsMax) {
            callback(Fail(k400BadRequest, "lpc_coefficients out of range",
                          "got " + std::to_string(lpc_coefficients) + ", expected [" +
                          std::to_string(xkl::analysis::kLpcCoefficientsMin) + ", " +
                          std::to_string(xkl::analysis::kLpcCoefficientsMax) +
                          "] (xkl.c:224)"));
            return;
        }
    }

    if (env.isMember("representation")) {
        if (!xkl::analysis::ParseRepresentation(
                env["representation"].asString(), &rep)) {
            callback(Fail(k400BadRequest, "unknown representation",
                          "one of: smoothed, critband, lpc, dft"));
            return;
        }
    }

    // Same PCM cache as /analyze: a UI scrubbing a cursor issues a slice per
    // move over one file, which is precisely the case section 5 says to cache
    // aggressively for.
    const std::string source_sha = xkl::io::Sha256File(path);
    const int want_rate = env["source"].isMember("resample_to")
                              ? env["source"]["resample_to"].asInt() : 0;
    std::string cached, container_name, resampler_used, pcm_sha;
    int capture_rate = 0, pcm_rate = 0;
    std::vector<std::int16_t> pcm;

    if (!LoadPcm(path, source_sha, want_rate, &container_name, &capture_rate,
                 &pcm_rate, &resampler_used, &pcm_sha, &pcm, &err)) {
        callback(Fail(k400BadRequest, "cannot prepare audio", err));
        return;
    }

    const std::int64_t centre =
        xkl::analysis::MsToSamples(t0_ms, pcm_rate);
    const xkl::analysis::SliceResult sl = xkl::analysis::AnalyseSlice(
        pcm.data(), static_cast<std::int64_t>(pcm.size()), pcm_rate,
        centre, window_ms, rep, lpc_coefficients);
    if (!sl.ok) {
        callback(Fail(k400BadRequest, "cannot analyse that slice", sl.error));
        return;
    }

    Json::Value manifest;
    manifest["source_uri"]      = uri;
    manifest["source_sha256"]   = source_sha;
    manifest["container"]       = container_name;
    manifest["capture_rate_hz"] = capture_rate;
    manifest["pcm_sample_rate"] = pcm_rate;
    manifest["pcm_sha256"]      = pcm_sha;
    manifest["resampler"]       = resampler_used;
    manifest["representation"]  = xkl::analysis::RepresentationName(rep);
    // 4.3: the resolved sample is echoed, so a client never derives it from
    // the milliseconds it sent.
    manifest["t0_samples"]      = static_cast<Json::Int64>(centre);
    manifest["window_samples"]  = sl.sizwin;
    manifest["dft_samples"]     = sl.sizfft;
    manifest["lpc_coefficients"] = sl.lpc_coefficients;

    Json::Value spectrum(Json::arrayValue);
    for (const float v : sl.spectrum) spectrum.append(v);

    // f0 = 0 is a real reading (unvoiced), not a null.
    Json::Value peaks(Json::arrayValue);
    for (std::size_t i = 0; i < sl.formant_hz.size(); ++i) {
        Json::Value pk;
        const int f = sl.formant_hz[i];
        // A negative frequency marks a HIDDEN formant - inferred from the
        // derivative rather than located as a peak, rendered "*" in the Motif
        // UI. The magnitude is the estimate either way.
        pk["freq_hz"] = f < 0 ? -f : f;
        pk["amp"]     = sl.formant_amp[i];
        pk["hidden"]  = f < 0;
        peaks.append(pk);
    }

    Json::Value root;
    root["_manifest"] = manifest;
    root["f0_hz"]     = sl.f0_hz;
    root["rms_db"]    = sl.rms_db;
    root["peaks"]     = peaks;
    root["spectrum"]  = spectrum;

    callback(HttpResponse::newHttpJsonResponse(root));
}

void AnalyzeController::results(
    const HttpRequestPtr &req,
    std::function<void(const HttpResponsePtr &)> &&callback,
    std::string key)
{
    (void)req;
    std::string ipc;
    if (!layers_->Get("layer:" + key, &ipc)) {
        callback(Fail(k404NotFound, "no result for that key",
                      "results are cached, not persisted; POST /analyze again "
                      "to recompute - the key is deterministic, so it will be "
                      "the same key"));
        return;
    }
    auto resp = HttpResponse::newHttpResponse();
    resp->setStatusCode(k200OK);
    resp->setContentTypeString(kArrowStream);
    resp->setBody(ipc);
    // 4.2: the key is derived from everything that determines the bytes, so
    // this response can never become stale.
    resp->addHeader("Cache-Control", "public, max-age=31536000, immutable");
    resp->addHeader("ETag", "\"" + key + "\"");
    callback(resp);
}

void AnalyzeController::capabilities(
    const HttpRequestPtr &req,
    std::function<void(const HttpResponsePtr &)> &&callback)
{
    (void)req;
    callback(HttpResponse::newHttpJsonResponse(registry_.Capabilities()));
}


namespace {

// 503 with Retry-After, and a body that says what is actually wrong. A caller
// that knows the queue is full can back off intelligently; one that gets a
// bare 503 can only guess.
drogon::HttpResponsePtr Overloaded(const xkl::service::WorkPoolStats& s) {
    Json::Value j;
    j["error"]  = "analysis queue is full";
    j["detail"] = "the work pool is bounded so that overload is refused rather "
                  "than absorbed - an unbounded queue would run this request "
                  "long after anyone wanted the answer";
    j["queued"]   = static_cast<Json::UInt64>(s.queued);
    j["running"]  = static_cast<Json::UInt64>(s.running);
    j["capacity"] = static_cast<Json::UInt64>(s.capacity);
    j["workers"]  = static_cast<Json::UInt64>(s.workers);
    auto resp = drogon::HttpResponse::newHttpJsonResponse(j);
    resp->setStatusCode(drogon::k503ServiceUnavailable);
    resp->addHeader("Retry-After", "1");
    return resp;
}

}  // namespace

void AnalyzeController::analyze(
    const HttpRequestPtr &req,
    std::function<void(const HttpResponsePtr &)> &&callback)
{
    auto cb = std::move(callback);
    if (!pool_->Submit([this, req, cb] { AnalyzeImpl(req, cb); })) {
        cb(Overloaded(pool_->Stats()));
    }
}

void AnalyzeController::spectralSlice(
    const HttpRequestPtr &req,
    std::function<void(const HttpResponsePtr &)> &&callback)
{
    auto cb = std::move(callback);
    if (!pool_->Submit([this, req, cb] { SpectralSliceImpl(req, cb); })) {
        cb(Overloaded(pool_->Stats()));
    }
}

void AnalyzeController::audio(
    const HttpRequestPtr &req,
    std::function<void(const HttpResponsePtr &)> &&callback)
{
    auto cb = std::move(callback);
    if (!pool_->Submit([this, req, cb] { AudioImpl(req, cb); })) {
        cb(Overloaded(pool_->Stats()));
    }
}

// The canonical PCM as a RIFF WAV.
//
// What makes this worth an endpoint rather than a file copy: the bytes served
// are the SAME samples the analysis ran on, after decoding and any resample -
// not the file on disk. A client drawing them is drawing the array the DSP
// measured, so a waveform and the numbers under it cannot be two different
// signals. It also means the browser never decodes or resamples, which is
// where a sample-domain mismatch would otherwise creep back in.
void AnalyzeController::AudioImpl(
    const HttpRequestPtr &req,
    std::function<void(const HttpResponsePtr &)> callback)
{
    const auto body = req->getJsonObject();
    if (body == nullptr) {
        callback(Fail(k400BadRequest, "body must be JSON"));
        return;
    }
    const Json::Value& env = *body;

    if (!env.isMember("source") || !env["source"].isMember("uri")) {
        callback(Fail(k400BadRequest, "source.uri is required"));
        return;
    }
    const std::string uri = env["source"]["uri"].asString();

    if (uri.rfind("file://", 0) == 0 && !PeerIsLoopback(req)) {
        callback(Fail(k403Forbidden, "file:// is permitted from loopback only",
                      "peer " + req->peerAddr().toIp()));
        return;
    }
    std::string path, uri_err;
    if (!PathFromFileUri(uri, &path, &uri_err)) {
        callback(Fail(k400BadRequest, "unsupported source.uri", uri_err));
        return;
    }

    const std::string source_sha = xkl::io::Sha256File(path);
    if (source_sha.empty()) {
        callback(Fail(k400BadRequest, "cannot read source", path));
        return;
    }
    const int want_rate = env["source"].isMember("resample_to")
                              ? env["source"]["resample_to"].asInt()
                              : 0;   // 0 = native (C16)

    std::string container_name, resampler_used, pcm_sha;
    int capture_rate = 0, pcm_rate = 0;
    std::vector<std::int16_t> pcm;
    std::string load_err;
    if (!LoadPcm(path, source_sha, want_rate, &container_name, &capture_rate,
                 &pcm_rate, &resampler_used, &pcm_sha, &pcm, &load_err)) {
        callback(Fail(k400BadRequest, "cannot prepare audio", load_err));
        return;
    }

    callback(WavResponse(pcm, pcm_rate, container_name, capture_rate,
                         resampler_used, pcm_sha));
}

void AnalyzeController::AnalyzeImpl(
    const HttpRequestPtr &req,
    std::function<void(const HttpResponsePtr &)> callback)
{
    const auto body = req->getJsonObject();
    if (body == nullptr) {
        callback(Fail(k400BadRequest, "body must be JSON"));
        return;
    }
    const Json::Value& env = *body;

    if (!env.isMember("source") || !env["source"].isMember("uri")) {
        callback(Fail(k400BadRequest, "source.uri is required"));
        return;
    }
    const std::string uri = env["source"]["uri"].asString();

    if (uri.rfind("file://", 0) == 0 && !PeerIsLoopback(req)) {
        // 403 before the path is even parsed.
        callback(Fail(k403Forbidden, "file:// is permitted from loopback only",
                      "peer " + req->peerAddr().toIp()));
        return;
    }
    std::string path, err;
    if (!PathFromFileUri(uri, &path, &err)) {
        callback(Fail(k400BadRequest, "unsupported source.uri", err));
        return;
    }

    if (!env.isMember("analyses") || !env["analyses"].isArray() ||
        env["analyses"].empty()) {
        callback(Fail(k400BadRequest, "analyses must be a non-empty array"));
        return;
    }
    std::vector<xkl::analysis::Request> requested;
    for (const Json::Value& a : env["analyses"]) {
        if (!a.isMember("type")) {
            callback(Fail(k400BadRequest, "each analysis needs a type"));
            return;
        }
        xkl::analysis::Request r;
        r.type   = a["type"].asString();
        r.params = a.isMember("params") ? a["params"]
                                        : Json::Value(Json::objectValue);
        requested.push_back(std::move(r));
    }

    const std::string source_sha = xkl::io::Sha256File(path);
    if (source_sha.empty()) {
        callback(Fail(k400BadRequest, "cannot read source", path));
        return;
    }
    const int want_rate = env["source"].isMember("resample_to")
                              ? env["source"]["resample_to"].asInt()
                              : 0;   // 0 = native (C16)

    // Cached PCM is keyed by what determines it: the source bytes and the
    // target rate. Never by path or mtime - two names for the same content
    // must hit the same entry, and a file whose contents changed must miss.
    std::string container_name, resampler_used, pcm_sha;
    int capture_rate = 0, pcm_rate = 0;
    std::vector<std::int16_t> pcm;
    std::string load_err;
    if (!LoadPcm(path, source_sha, want_rate, &container_name, &capture_rate,
                 &pcm_rate, &resampler_used, &pcm_sha, &pcm, &load_err)) {
        callback(Fail(k400BadRequest, "cannot prepare audio", load_err));
        return;
    }

    const std::int64_t total = static_cast<std::int64_t>(pcm.size());

    // Plan before analysing: dependency expansion decides the node set, and
    // the span must be widened by the WIDEST context over that set, not by any
    // one analyzer's. A narrower span would starve whichever node needs most.
    xkl::analysis::SourceInfo src;
    src.source_uri           = uri;
    src.source_sha256        = source_sha;
    src.capture_rate_hz      = capture_rate;
    src.container            = container_name;
    src.pcm_sample_rate      = pcm_rate;
    src.pcm_duration_samples = total;
    src.pcm_sha256           = pcm_sha;
    src.resampler            = resampler_used;

    const xkl::analysis::Plan plan = xkl::analysis::PlanRequest(
        registry_, requested, src.pcm_sha256, pcm_rate);
    if (!plan.ok()) {
        callback(Fail(k400BadRequest, "cannot plan the request", plan.error));
        return;
    }
    const std::int64_t context = plan.max_context;

    std::int64_t want_from = 0, want_to = 0;
    if (env.isMember("range")) {
        const Json::Value& rg = env["range"];
        if (rg.isMember("t0_ms")) {
            if (!rg["t0_ms"].isNumeric()) {
                callback(Fail(k400BadRequest, "range.t0_ms must be a number"));
                return;
            }
            want_from = xkl::analysis::MsToSamples(rg["t0_ms"].asDouble(),
                                                   pcm_rate);
        }
        if (rg.isMember("t1_ms")) {
            if (!rg["t1_ms"].isNumeric()) {
                callback(Fail(k400BadRequest, "range.t1_ms must be a number"));
                return;
            }
            want_to = xkl::analysis::MsToSamples(rg["t1_ms"].asDouble(),
                                                 pcm_rate);
        }
        if (want_to > 0 && want_to <= want_from) {
            callback(Fail(k400BadRequest, "range.t1_ms must exceed t0_ms"));
            return;
        }
    }
    const xkl::analysis::ResolvedRange rr =
        xkl::analysis::ResolveRange(want_from, want_to, total, context);

    xkl::analysis::AnalysisCtx ctx;
    ctx.sample_rate_hz = pcm_rate;
    ctx.samples        = pcm.data() + rr.span_first;
    ctx.frames         = rr.span_frames;
    ctx.first_sample   = rr.span_first;
    ctx.total_frames   = total;
    ctx.range_from     = rr.from;
    ctx.range_to       = rr.to;

    // One decode and one resample, shared by every node - which is the whole
    // reason the planner exists (4.1).
    std::vector<std::unique_ptr<xkl::analysis::ArrowBufferSink>> sinks;
    for (const auto& node : plan.nodes) {
        if (!node.emits_layer) continue;      // wave.pcm produces no rows
        // Rate-aware parameter check, before anything is computed. A failure
        // here is the caller's, so it is a 400 - unlike a run() failure, which
        // means the planner handed the analyzer a span it could not use.
        if (node.spec->validate) {
            std::string verr;
            if (!node.spec->validate(*node.params, ctx.sample_rate_hz, &verr)) {
                callback(Fail(k400BadRequest,
                              "invalid parameters for " + node.type, verr));
                return;
            }
        }

        auto sink = std::make_unique<xkl::analysis::ArrowBufferSink>(src);
        std::string rerr;
        if (!node.spec->run(ctx, *node.params, *sink, &rerr)) {
            callback(Fail(k500InternalServerError,
                          "analysis failed for " + node.type, rerr));
            return;
        }
        if (!sink->error().empty()) {
            callback(Fail(k500InternalServerError,
                          "could not encode " + node.type, sink->error()));
            return;
        }
        // Immutable by construction: the key covers the signal, the analyzer,
        // its params and its dependencies. GET /results/{key} serves this.
        layers_->Put("layer:" + node.key, sink->ipc());
        sinks.push_back(std::move(sink));
    }
    if (sinks.empty()) {
        callback(Fail(k400BadRequest, "no analysis produced a layer",
                      "wave.pcm emits none by design; the waveform travels by "
                      "URL, not as rows"));
        return;
    }

    // Section 4.8 content negotiation.
    const std::string accept = req->getHeader("Accept");
    const bool wants_arrow = accept.find(kArrowStream) != std::string::npos;

    // C11: the ETag keys on everything that determines the bytes - the signal,
    // every layer produced, and the range. A range-scoped result is a
    // different response from a whole-file one.
    std::string etag_material = src.pcm_sha256;
    for (const auto& sk : sinks) etag_material += "\x1f" + sk->spec().layer_id;
    etag_material += "\x1f" + std::to_string(rr.from) + ":" +
                     std::to_string(rr.to);
    const std::string etag =
        "\"" + xkl::io::Sha256Bytes(etag_material.data(),
                                     etag_material.size()).substr(0, 32) + "\"";

    if (req->getHeader("If-None-Match") == etag) {
        auto resp = HttpResponse::newHttpResponse();
        resp->setStatusCode(k304NotModified);
        resp->addHeader("ETag", etag);
        callback(resp);
        return;
    }

    if (wants_arrow) {
        // An Arrow IPC stream carries exactly ONE schema (V2.0), and v2 layers
        // have genuinely different column types - so several layers cannot
        // share a stream without erasing types. V2.4 recommends one stream per
        // layer and is explicit that bundling several is "a packaging problem,
        // not a schema problem", which it leaves open.
        //
        // Rather than inventing a packaging here, a multi-layer request is
        // directed at JSON, where each layer carries its content-addressed key.
        // GET /results/{key} then serves one layer as one stream. That works
        // under either side of V2.4.
        if (sinks.size() != 1) {
            callback(Fail(k406NotAcceptable,
                          "an Arrow stream carries one layer",
                          "this request produced " +
                          std::to_string(sinks.size()) +
                          "; request Accept: application/json, which lists "
                          "each layer and its key"));
            return;
        }
        auto resp = HttpResponse::newHttpResponse();
        resp->setStatusCode(k200OK);
        resp->setContentTypeString(kArrowStream);
        resp->setBody(sinks[0]->ipc());
        resp->addHeader("ETag", etag);
        callback(resp);
        return;
    }

    // JSON. C13: inline only under the limit, and a 400 naming the offender
    // otherwise, so the caller knows which layer to move rather than guessing.
    std::size_t inline_bytes = 0;
    for (const auto& sk : sinks) {
        inline_bytes += sk->t0().size() * sizeof(std::int64_t) +
                        sk->values().size() * sizeof(std::int32_t);
    }
    if (inline_bytes > kInlineBytesLimit) {
        std::string detail;
        for (const auto& sk : sinks) {
            detail += sk->spec().layer_id + " (" +
                      std::to_string(sk->frames_written()) + " frames) ";
        }
        callback(Fail(k400BadRequest, "result too large to inline",
                      detail + "total " + std::to_string(inline_bytes) +
                      " bytes, limit " + std::to_string(kInlineBytesLimit)));
        return;
    }

    Json::Value manifest;
    manifest["source_uri"]           = src.source_uri;
    manifest["source_sha256"]        = src.source_sha256;
    manifest["container"]            = src.container;
    manifest["capture_rate_hz"]      = src.capture_rate_hz;
    manifest["pcm_sample_rate"]      = src.pcm_sample_rate;
    manifest["pcm_duration_samples"] =
        static_cast<Json::Int64>(src.pcm_duration_samples);
    manifest["pcm_sha256"]           = src.pcm_sha256;
    manifest["resampler"]            = src.resampler;
    manifest["range_from_samples"]   = static_cast<Json::Int64>(rr.from);
    manifest["range_to_samples"]     = static_cast<Json::Int64>(rr.to);

    // The resolved plan, so a caller can see what its request expanded into -
    // including the nodes it did not ask for but depends on.
    Json::Value planned(Json::arrayValue);
    for (const auto& node : plan.nodes) {
        Json::Value n;
        n["type"]        = node.type;
        n["layer_id"]    = node.layer_id;
        n["key"]         = node.key;
        n["emits_layer"] = node.emits_layer;
        planned.append(n);
    }
    manifest["plan"] = planned;

    Json::Value layers(Json::arrayValue);
    std::size_t si = 0;
    for (const auto& node : plan.nodes) {
        if (!node.emits_layer) continue;
        const auto& sk = *sinks[si++];

        Json::Value layer;
        layer["layer_id"]       = sk.spec().layer_id;
        layer["type"]           = sk.spec().type;
        layer["key"]            = node.key;
        layer["dim"]            = sk.spec().dim;
        layer["hop_samples"]    = static_cast<Json::Int64>(sk.spec().hop_samples);
        layer["window_samples"] = static_cast<Json::Int64>(sk.spec().window_samples);
        layer["frames"]         = static_cast<Json::Int64>(sk.frames_written());

        Json::Value t0(Json::arrayValue), values(Json::arrayValue);
        for (const auto v : sk.t0())     t0.append(static_cast<Json::Int64>(v));
        for (const auto v : sk.values()) values.append(v);
        layer["t0"]     = t0;
        layer["values"] = values;
        layers.append(layer);
    }

    Json::Value root;
    root["_manifest"] = manifest;
    root["layers"]    = layers;

    auto resp = HttpResponse::newHttpJsonResponse(root);
    resp->addHeader("ETag", etag);
    callback(resp);
}
