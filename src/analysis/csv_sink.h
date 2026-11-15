#pragma once
//
// A LayerSink that writes CSV. Deliberately trivial.
//
// It exists so the sink interface has two implementations. With one, nothing
// distinguishes "the abstraction is right" from "the abstraction is whatever
// ArrowLayerSink happens to do", and nothing proves the Arrow encoding is
// faithful rather than merely self-consistent - a round trip through a single
// writer/reader pair agrees with itself even when both are wrong.
//
// Tests compare the CSV against the Arrow for the same run: same frames in,
// two encodings out, and they must agree.
//
#include <cstdio>
#include <string>

#include "layer_sink.h"

namespace xkl::analysis {

class CsvLayerSink : public LayerSink {
public:
    explicit CsvLayerSink(std::string dir);
    ~CsvLayerSink() override;

    void BeginLayer(const LayerSpec& spec) override;
    void EmitFrame(std::int64_t t0_samples,
                   const std::int32_t* values, int dim) override;
    void EmitFrame(std::int64_t t0_samples,
                   const float* values, int dim) override;
    void EndLayer() override;

    const std::string& error() const { return error_; }

private:
    std::string dir_;
    std::string error_;
    std::FILE*  fp_ = nullptr;
    int         dim_ = 0;
};

}  // namespace xkl::analysis
