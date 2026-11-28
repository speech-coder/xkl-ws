// The command line (--listen / --config) and the YAML-to-JSON step it relies on.
//
// Run from the repository root: one check loads the real config/config.yaml, because the
// types Drogon is handed are what matter, and a hand-made sample would only show that the
// converter agrees with itself.
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include "cli.h"

namespace {
int failures = 0;
void Check(const std::string& what, bool ok) {
    std::printf("%-4s %s\n", ok ? "OK" : "FAIL", what.c_str());
    if (!ok) ++failures;
}

using xkl::service::CliOptions;

bool Parse(std::vector<std::string> args, CliOptions* o, std::string* err) {
    std::vector<const char*> argv{"xkl-ws"};
    for (auto& a : args) argv.push_back(a.c_str());
    return xkl::service::ParseArgs(static_cast<int>(argv.size()), argv.data(), o, err);
}

bool Rejects(std::vector<std::string> args) {
    CliOptions o;
    std::string err;
    return !Parse(args, &o, &err) && !err.empty();
}

std::string WriteTemp(const std::string& name, const std::string& text) {
    std::string path = "/tmp/xkl-cli-test-" + name + ".yaml";
    std::ofstream(path) << text;
    return path;
}

// Comparisons that report a wrong type as false instead of throwing out of the test.
bool IsInt(const Json::Value& v, long long want) { return v.isInt64() && v.asInt64() == want; }
bool IsNum(const Json::Value& v, double want) { return v.isNumeric() && v.asDouble() == want; }

bool Throws(const std::string& path) {
    try {
        xkl::service::LoadYamlAsJson(path);
    } catch (const std::exception&) {
        return true;
    }
    return false;
}
}  // namespace

int main() {
    using xkl::service::LoadYamlAsJson;
    using xkl::service::ReplaceListeners;

    // ---- arguments ---------------------------------------------------------------------------
    {
        CliOptions o;
        std::string err;
        Check("no arguments: the file as before (no listen override, default path)",
              Parse({}, &o, &err) && !o.has_listen && o.config == "config/config.yaml" && !o.help);
    }
    {
        CliOptions o;
        std::string err;
        Check("--listen 127.0.0.1:N: this machine only, the address spelled out",
              Parse({"--listen", "127.0.0.1:3100"}, &o, &err) && o.has_listen && o.host == "127.0.0.1" && o.port == 3100);
    }
    {
        CliOptions o;
        std::string err;
        Check("--listen=HOST:PORT", Parse({"--listen=127.0.0.1:41234"}, &o, &err) && o.port == 41234 && o.host == "127.0.0.1");
    }
    {
        CliOptions o;
        std::string err;
        Check("--listen 0.0.0.0:N: every interface, when that is meant", Parse({"--listen", "0.0.0.0:3100"}, &o, &err) && o.host == "0.0.0.0" && o.port == 3100);
    }
    {
        CliOptions o;
        std::string err;
        Check("--listen takes a name too", Parse({"--listen", "localhost:3100"}, &o, &err) && o.host == "localhost" && o.port == 3100);
    }
    {
        CliOptions o;
        std::string err;
        Check("--listen takes an IPv6 address in brackets", Parse({"--listen=[::1]:3100"}, &o, &err) && o.host == "::1" && o.port == 3100);
    }
    {
        CliOptions o;
        std::string err;
        Check("--config PATH, with and without --port",
              Parse({"--config", "/etc/xkl-ws/config.yaml"}, &o, &err) && o.config == "/etc/xkl-ws/config.yaml" && !o.has_listen &&
                  Parse({"--listen", "127.0.0.1:9", "--config=/x.yaml"}, &o, &err) && o.config == "/x.yaml" && o.has_listen);
    }
    {
        CliOptions o;
        std::string err;
        Check("-h and --help", Parse({"-h"}, &o, &err) && o.help && Parse({"--help"}, &o, &err) && o.help);
    }
    Check("--port is not a flag: a port alone would leave the address to a default", Rejects({"--port", "3000"}) && Rejects({"--port=3000"}));
    Check("an unknown argument is refused, not ignored", Rejects({"--listn", "127.0.0.1:3000"}) && Rejects({"3000"}) && Rejects({"--verbose"}));
    Check("a flag without its value is refused", Rejects({"--listen"}) && Rejects({"--config"}) && Rejects({"--config="}));
    for (const char* bad : {"3000", ":3000", "localhost", "host:", "host:0", "host:70000", "host:-1", "host:abc", "host:12a", "host:3000.5",
                            "host:99999999999", "a b:3000", "[::1:3000", "::1]:3000", ""})
        Check(std::string("--listen '") + bad + "' is refused", Rejects({"--listen", bad}));

    // ---- YAML as JSON --------------------------------------------------------------------------
    {
        std::string p = WriteTemp("types", R"(# comment
text: hello
quoted_number: "0"
quoted_bool: "false"
number: 8
negative: -3
zero: 0
decimal: 2.5
exp: 1e3
yes_word: yes
flag: true
off: false
nothing: null
empty:
big: 99999999999999999999
nested:
  list:
    - a: 1
      b: "x"
    - a: 2
)");
        Json::Value v = LoadYamlAsJson(p);
        Check("a bare word is a string, a quoted number is a string, a quoted bool is a string",
              v["text"] == "hello" && v["quoted_number"].isString() && v["quoted_number"] == "0" && v["quoted_bool"].isString());
        Check("integers are integers (positive, negative, zero)",
              IsInt(v["number"], 8) && IsInt(v["negative"], -3) && IsInt(v["zero"], 0));
        Check("decimals are numbers", v["decimal"].isDouble() && IsNum(v["decimal"], 2.5) && v["exp"].isDouble() && IsNum(v["exp"], 1000.0));
        Check("true and false are booleans", v["flag"].isBool() && v["flag"].asBool() && v["off"].isBool() && !v["off"].asBool());
        Check("yes is a string (YAML 1.1's boolean spellings are not taken)", v["yes_word"].isString() && v["yes_word"] == "yes");
        Check("null and empty are null", v["nothing"].isNull() && v["empty"].isNull());
        Check("an integer too big for 64 bits keeps its digits as a string", v["big"].isString() && v["big"] == "99999999999999999999");
        Check("sequences and nesting survive",
              v["nested"]["list"].isArray() && v["nested"]["list"].size() == 2 && IsInt(v["nested"]["list"][0]["a"], 1) &&
                  v["nested"]["list"][0]["b"] == "x" && IsInt(v["nested"]["list"][1]["a"], 2));
    }
    Check("a missing file is an error that names it", [] {
        try {
            LoadYamlAsJson("/tmp/xkl-cli-test-does-not-exist.yaml");
        } catch (const std::exception& e) {
            return std::string(e.what()).find("does-not-exist") != std::string::npos;
        }
        return false;
    }());
    Check("a file that is not a mapping is an error", Throws(WriteTemp("list", "- a\n- b\n")) && Throws(WriteTemp("scalar", "just text\n")));
    Check("a file that is not YAML is an error", Throws(WriteTemp("bad", "a: [unclosed\n")));

    // ---- the real configuration ------------------------------------------------------------------
    {
        Json::Value c = LoadYamlAsJson("config/config.yaml");
        Check("real config: listeners is a list of one, with a numeric port and boolean https",
              c["listeners"].isArray() && c["listeners"].size() == 1 && c["listeners"][0]["port"].isInt() && c["listeners"][0]["https"].isBool());
        Check("real config: threads and sessions are a number and a boolean",
              c["app"]["threads_num"].isInt() && c["app"]["enable_session"].isBool());
        Check("real config: an empty quoted string stays a string", c["app"]["log"]["log_path"].isString());
        Check("real config: the work-pool limits are numbers",
              c["custom_config"]["limits"]["work_pool_threads"].isInt() && c["custom_config"]["limits"]["queue_depth"].isInt());
        Check("real config: the S3 settings are strings",
              c["custom_config"]["s3"]["endpoint"].isString() && c["custom_config"]["s3"]["access_key"].isString() && c["custom_config"]["s3"]["bucket"].isString());
        Json::Value before = c;
        ReplaceListeners(c, "127.0.0.1", 4242);
        Check("replacing the listeners leaves exactly one, as asked",
              c["listeners"].size() == 1 && c["listeners"][0]["address"] == "127.0.0.1" && IsInt(c["listeners"][0]["port"], 4242) &&
                  c["listeners"][0]["https"] == false);
        before.removeMember("listeners");
        Json::Value after = c;
        after.removeMember("listeners");
        Check("...and changes nothing else", before == after);
    }

    std::printf("\n%s\n", failures == 0 ? "ALL PASSED" : "SOME FAILED");
    return failures == 0 ? 0 : 1;
}
