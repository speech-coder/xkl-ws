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

#include "layer_sink.h"

namespace xkl::analysis {

class ArrowLayerSink : public LayerSink {
public:
    // `dir` receives one file per layer, named <layer_id>.arrow.
    ArrowLayerSink(std::string dir, SourceInfo source);
    ~ArrowLayerSink() override;

    void BeginLayer(const LayerSpec& spec) override;
    void EmitFrame(std::int64_t t0_samples,
                   const std::int32_t* values, int dim) override;
    void EndLayer() override;

    // Empty until something fails; the sink never throws at an analyzer.
    const std::string& error() const;
    std::int64_t frames_written() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace xkl::analysis
