#pragma once
//
// A LayerSink that writes Arrow IPC - one stream per layer (V2.4).
//
// This is the only place in the service that knows the wire format. Analyzers
// emit frames; this decides they become RecordBatches with schema metadata
// per xkl-arrow-schema.md V2.1.
//
#include <memory>
#include <string>
#include <vector>

#include "layer_sink.h"

namespace xkl::analysis {

// Accumulates frames and serialises them as an Arrow IPC stream in memory.
//
// Needed because the HTTP path has nowhere to put a file: POST /analyze either
// streams the bytes back or inlines them as JSON. The file-writing sink below
// stays for the CLI probes and for output.uri when that lands.
class ArrowBufferSink : public LayerSink {
public:
    explicit ArrowBufferSink(SourceInfo source);
    ~ArrowBufferSink() override;

    void BeginLayer(const LayerSpec& spec) override;
    void EmitFrame(std::int64_t t0_samples,
                   const std::int32_t* values, int dim) override;
    void EmitFrame(std::int64_t t0_samples,
                   const float* values, int dim) override;
    void EndLayer() override;

    const std::string& error() const;
    std::int64_t frames_written() const;
    const LayerSpec& spec() const;

    // Serialised IPC stream, valid after EndLayer.
    const std::string& ipc() const;

    // The frames as emitted, for the JSON inline path (C13) - so the JSON and
    // the Arrow describe the same run rather than two analyses.
    const std::vector<std::int64_t>& t0() const;
    const std::vector<std::int32_t>& values() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class ArrowLayerSink : public LayerSink {
public:
    // `dir` receives one file per layer, named <layer_id>.arrow.
    ArrowLayerSink(std::string dir, SourceInfo source);
    ~ArrowLayerSink() override;

    void BeginLayer(const LayerSpec& spec) override;
    void EmitFrame(std::int64_t t0_samples,
                   const std::int32_t* values, int dim) override;
    void EmitFrame(std::int64_t t0_samples,
                   const float* values, int dim) override;
    void EndLayer() override;

    // Empty until something fails; the sink never throws at an analyzer.
    const std::string& error() const;
    std::int64_t frames_written() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace xkl::analysis
