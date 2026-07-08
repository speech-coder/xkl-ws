#pragma once
#include <string>

// Purely syntactic check for stored waveform-state documents: does the text
// parse as YAML (JSON is a YAML subset, so this covers both), and does it
// self-identify with a top-level schema{name,version} reference?
//
// This deliberately does NOT validate the document against any schema's
// rules - that's the client's responsibility. It only guards against
// storing unparseable garbage or documents that don't even claim to follow
// a schema, and reports specifically which check failed (unlike xkl's own
// legacy parsers, which fail silently or with a generic message).
namespace DocCheck
{

struct Result
{
    bool ok = false;
    std::string error;  // set when ok == false, names the specific failure
};

Result check(const std::string &yamlOrJsonText);

}  // namespace DocCheck
