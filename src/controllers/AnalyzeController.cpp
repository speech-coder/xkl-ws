#include "AnalyzeController.h"

#include <json/json.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "arrow_sink.h"
#include "audio_decode.h"
#include "digest.h"
#include "resample.h"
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
}

void AnalyzeController::capabilities(
    const HttpRequestPtr &req,
    std::function<void(const HttpResponsePtr &)> &&callback)
{
    (void)req;
    callback(HttpResponse::newHttpJsonResponse(registry_.Capabilities()));
}

void AnalyzeController::analyze(
    const HttpRequestPtr &req,
    std::function<void(const HttpResponsePtr &)> &&callback)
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

    const xkl::io::DecodeResult d = xkl::io::DecodeFile(path);
    if (!d.ok) {
        callback(Fail(k400BadRequest, "cannot decode source", d.error));
        return;
    }

    // C16: native rate unless resample_to is given.
    const int target = env["source"].isMember("resample_to")
                           ? env["source"]["resample_to"].asInt()
                           : d.sample_rate_hz;
    const xkl::io::ResampleResult rs =
        xkl::io::Resample(d.samples.data(), d.frames, d.sample_rate_hz, target);
    if (!rs.ok) {
        callback(Fail(k400BadRequest, "cannot resample", rs.error));
        return;
    }

    xkl::analysis::AnalysisCtx ctx;
    ctx.sample_rate_hz = rs.rate_hz;
    // Section 4.3: two request shapes, and times are milliseconds at the API
    // boundary because a client cannot know the canonical rate before it asks.
    // The server resolves to samples with one rounding rule and echoes the
    // result, so a client never derives frame indices from the ms it sent.
    const std::int64_t total = static_cast<std::int64_t>(rs.samples.size());

    // Plan before analysing: dependency expansion decides the node set, and
    // the span must be widened by the WIDEST context over that set, not by any
    // one analyzer's. A narrower span would starve whichever node needs most.
    xkl::analysis::SourceInfo src;
    src.source_uri           = uri;
    src.source_sha256        = xkl::io::Sha256File(path);
    src.capture_rate_hz      = d.sample_rate_hz;
    src.container            = xkl::io::ContainerName(d.container);
    src.pcm_sample_rate      = rs.rate_hz;
    src.pcm_duration_samples = total;
    src.pcm_sha256           = xkl::io::Sha256Bytes(
        rs.samples.data(), rs.samples.size() * sizeof(std::int16_t));
    src.resampler            = rs.resampler;

    const xkl::analysis::Plan plan = xkl::analysis::PlanRequest(
        registry_, requested, src.pcm_sha256, rs.rate_hz);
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
                                                   rs.rate_hz);
        }
        if (rg.isMember("t1_ms")) {
            if (!rg["t1_ms"].isNumeric()) {
                callback(Fail(k400BadRequest, "range.t1_ms must be a number"));
                return;
            }
            want_to = xkl::analysis::MsToSamples(rg["t1_ms"].asDouble(),
                                                 rs.rate_hz);
        }
        if (want_to > 0 && want_to <= want_from) {
            callback(Fail(k400BadRequest, "range.t1_ms must exceed t0_ms"));
            return;
        }
    }
    const xkl::analysis::ResolvedRange rr =
        xkl::analysis::ResolveRange(want_from, want_to, total, context);

    ctx.samples        = rs.samples.data() + rr.span_first;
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
