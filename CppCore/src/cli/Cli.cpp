#include "cli/Cli.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

#include "assistant/AssistantSession.hpp"
#include "build/BuildService.hpp"
#include "compiler/TaskflowGenerator.hpp"
#include "core/Graph.hpp"
#include "mcp/McpClient.hpp"
#include "mcp/McpErrors.hpp"
#include "memory/MemoryAbProtocol.hpp"
#include "memory/MemoryService.hpp"
#include "native/NativeTools.hpp"
#include "platform/Process.hpp"
#include "project/RunnerSecurity.hpp"
#include "rt/MemoryFailure.hpp"
#include "rt/McpTools.hpp"
#include "rt/ModelRouter.hpp"
#include "rt/compress/CodeCompressor.hpp"
#include "rt/compress/ContentRouter.hpp"
#include "rt/compress/LogCompressor.hpp"
#include "rt/compress/ProseCompressor.hpp"
#include "rt/compress/ProseModel.hpp"
#include "rt/compress/ProseRecommendation.hpp"
#include "rt/compress/ProseTokenizer.hpp"
#include "rt/compress/SmartCrusher.hpp"
#include "rt/compress/Tokens.hpp"
#include "util/Json.hpp"

#include <sqlite3.h>

namespace taskforge {
namespace cli {

namespace fs = std::filesystem;
using json = taskforge::Json;

namespace {

constexpr int kExitRuntime = 1;
constexpr int kExitUsage = 2;
constexpr int kExitConfig = 3;
constexpr int kExitDependency = 4;
constexpr int kExitPreflight = 5;
constexpr int kExitTimeout = 124;

struct Options {
    bool json = false;
    bool quiet = false;
    bool noColor = false;
    bool ci = false;
    bool help = false;
    int timeoutSeconds = 0;
    fs::path root;
    fs::path project;
    fs::path graph;
    fs::path report;
    fs::path batchFile;
    fs::path stateFile;
    fs::path answersFile;
    bool resume = false;
    std::vector<std::string> requireEnv;
};

struct ProjectPaths {
    bool ok = false;
    std::string error;
    fs::path root;
    fs::path graph;
    std::string projectId;
};

// E9: executado depois de executeBuild, que precisa estar definido.
int runMemoryAbExecutor(const fs::path& suitePath, const fs::path& pipelinePath,
                        const std::string& nodeId, int repetitions, long long seed,
                        const fs::path& root, const std::string& projectId,
                        const fs::path& dbPath, bool jsonOutput);

std::string version() {
#ifdef ARESTRIX_CLI_VERSION
    return ARESTRIX_CLI_VERSION;
#else
    return "dev";
#endif
}

void printVersion(bool asJson) {
    if (asJson) {
        json out{{"name", "arestrix-cli"}, {"version", version()}};
        std::cout << out.dump() << "\n";
    } else {
        std::cout << "arestrix-cli " << version() << "\n";
    }
}

void printHelp() {
    std::cout <<
        "arestrix-cli " << version() << "\n\n"
        "Uso:\n"
        "  arestrix-cli run <grafo.json> [opcoes]\n"
        "  arestrix-cli run --project <pasta> [opcoes]\n"
        "  arestrix-cli gen <grafo.json>\n"
        "  arestrix-cli compress <arquivo> [--prose] [--model-dir <pasta>] [--json]\n"
        "  arestrix-cli check [--project <pasta> | <grafo.json>] [opcoes]\n"
        "  arestrix-cli env set <NOME> [--stdin | --value <valor>] [--json]\n"
        "  arestrix-cli env reset <NOME> [--json]\n"
        "  arestrix-cli env list [--json]\n"
        "  arestrix-cli env check <NOME>... [--json]\n"
        "  arestrix-cli doctor [--project <pasta>] [--json]\n"
        "  arestrix-cli memory report|trace|health|claims|paths|bridges|prune|purge|proposals|embeddings|reindex|consolidate|workspace|promote|unpromote|state|ab [--project <pasta>] [opcoes]\n"
        "  arestrix-cli mcp list|test|tools [id] [--project <pasta>] [--json]\n"
        "  arestrix-cli project info|validate|graphs [--project <pasta>] [--json]\n"
        "  arestrix-cli verify-runner <runner_manifest.json> [--public-key <hex> | --public-key-file <arquivo>] [--required] [--json]\n"
        "  arestrix-cli sign-runner <runner_manifest.json> [--key <hex> | --key-file <arquivo>] [--algorithm ed25519|hmac-sha256] [--issuer <nome>] [--key-id <id>] [--required] [--json]\n"
        "  arestrix-cli runner-keygen [--json]\n"
        "  arestrix-cli completion powershell|bash|zsh\n"
        "  arestrix-cli version [--json]\n\n"
        "  --ci                    Equivale a --json --quiet --no-color e timeout padrao de 900s\n\n"
        "Opcoes globais:\n"
        "  --no-user-env           Nao carrega credenciais persistidas do usuario (CI/testes)\n"
        "                          Equivale a ARESTRIX_DISABLE_USER_ENV=1\n\n"
        "Opcoes de run:\n"
        "  --root <pasta>          Raiz do projeto (padrao: diretorio atual)\n"
        "  --project <pasta>       Le arestrix.project.json e usa o pipeline primario\n"
        "  --json                  Emite eventos JSONL (phase/log/telemetry/result)\n"
        "  --quiet                 Suprime fases, logs e telemetria\n"
        "  --no-color              Sem cores (aceito para compatibilidade)\n"
        "  --timeout <segundos>    Cancela o pipeline ao estourar (0 = sem limite)\n"
        "  --report <arquivo>      Grava um resumo JSON mesmo em falha\n"
        "  --answers <arquivo>     Respostas JSON para vertices de interacao (CI/testes)\n"
        "  --batch <arquivo.json>  Executa itens sequenciais de um manifesto de lote\n"
        "  --state <arquivo>       Checkpoint do lote (padrao .arestrix/batch-state.json)\n"
        "  --resume                Pula itens ja concluidos no checkpoint\n\n"
        "Opcoes de check:\n"
        "  --require-env <NOME>    Exige a variavel (pode repetir ou separar por virgula)\n\n"
        "Variaveis de ambiente sao gravadas no mesmo cofre do Studio:\n"
        "  Windows: HKCU\\Environment | Linux: ~/.config/arestrix/env\n"
        "Para segredos, prefira stdin:  \"valor\" | arestrix-cli env set DEEPSEEK_API_KEY\n";
}

bool parsePositiveInt(const std::string& text, int& out) {
    try {
        size_t used = 0;
        int value = std::stoi(text, &used);
        if (used != text.size() || value < 0) return false;
        out = value;
        return true;
    } catch (...) {
        return false;
    }
}

bool validEnvName(const std::string& name) {
    if (name.empty() || name.size() > 128) return false;
    for (unsigned char c : name)
        if (!(std::isalnum(c) || c == '_')) return false;
    return true;
}

std::string trimTrailingNewlines(std::string value) {
    while (!value.empty() && (value.back() == '\n' || value.back() == '\r')) value.pop_back();
    return value;
}

std::string persistedOrProcessEnv(const std::string& name) {
    std::string value = platform::getEnv(name);
    if (value.empty()) value = platform::getPersistedEnv(name);
    return value;
}

bool readJsonFile(const fs::path& path, json& out, std::string& error) {
    try {
        out = jsonutil::parseFile(path);
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

ProjectPaths resolveProject(const fs::path& projectInput) {
    ProjectPaths out;
    std::error_code ec;
    fs::path root = fs::absolute(projectInput, ec);
    if (root.filename() == "arestrix.project.json") root = root.parent_path();
    out.root = root;
    const fs::path manifest = root / "arestrix.project.json";
    if (!fs::is_regular_file(manifest, ec)) {
        out.error = "arestrix.project.json nao encontrado em " + root.string();
        return out;
    }
    json j;
    if (!readJsonFile(manifest, j, out.error)) {
        out.error = "manifesto invalido: " + out.error;
        return out;
    }
    out.projectId = j.value("projectId", std::string("default"));
    fs::path pipeline;
    if (j.contains("pipelines") && j["pipelines"].is_array()) {
        for (const auto& item : j["pipelines"]) {
            if (!item.is_object()) continue;
            const std::string file = item.value("file", std::string());
            if (file.empty()) continue;
            if (pipeline.empty() || item.value("isPrimary", false)) pipeline = root / file;
            if (item.value("isPrimary", false)) break;
        }
    }
    if (pipeline.empty()) {
        out.error = "manifesto sem pipeline em pipelines[].file";
        return out;
    }
    if (!fs::is_regular_file(pipeline, ec)) {
        out.error = "pipeline nao encontrado: " + pipeline.string();
        return out;
    }
    out.graph = pipeline;
    out.ok = true;
    return out;
}

bool loadGraph(const fs::path& graphFile, core::Graph& graph, std::string& error) {
    try {
        auto j = jsonutil::parseFile(graphFile);
        if (j.contains("schema") && j["schema"].is_object()) graph.fromJson(j["schema"]);
        else graph.fromJson(j);
        return true;
    } catch (const std::exception& ex) {
        error = ex.what();
        return false;
    }
}

void emitEvent(const json& event, bool asJson) {
    if (asJson) std::cout << event.dump() << "\n";
}

bool parseOptions(const std::vector<std::string>& args, size_t start, Options& opt, std::string& error) {
    for (size_t i = start; i < args.size(); ++i) {
        const std::string& a = args[i];
        auto next = [&](const char* flag, std::string& target) -> bool {
            if (i + 1 >= args.size()) { error = std::string("faltou valor para ") + flag; return false; }
            target = args[++i];
            return true;
        };
        if (a == "--json") opt.json = true;
        else if (a == "--quiet") opt.quiet = true;
        else if (a == "--no-color") opt.noColor = true;
        else if (a == "--ci") opt.ci = true;
        else if (a == "--help" || a == "-h") opt.help = true;
        else if (a == "--root") { std::string v; if (!next("--root", v)) return false; opt.root = v; }
        else if (a == "--project") { std::string v; if (!next("--project", v)) return false; opt.project = v; }
        else if (a == "--report") { std::string v; if (!next("--report", v)) return false; opt.report = v; }
        else if (a == "--batch") { std::string v; if (!next("--batch", v)) return false; opt.batchFile = v; }
        else if (a == "--answers") { std::string v; if (!next("--answers", v)) return false; opt.answersFile = v; }
        else if (a == "--state") { std::string v; if (!next("--state", v)) return false; opt.stateFile = v; }
        else if (a == "--resume") opt.resume = true;
        else if (a == "--timeout") {
            std::string v;
            if (!next("--timeout", v)) return false;
            if (!parsePositiveInt(v, opt.timeoutSeconds)) { error = "timeout invalido: " + v; return false; }
        } else if (a == "--require-env") {
            std::string v;
            if (!next("--require-env", v)) return false;
            std::stringstream ss(v);
            std::string part;
            while (std::getline(ss, part, ',')) if (!part.empty()) opt.requireEnv.push_back(part);
        } else if (a.rfind("--", 0) == 0) {
            error = "opcao desconhecida: " + a;
            return false;
        } else if (opt.graph.empty()) {
            opt.graph = a;
        } else {
            error = "argumento extra: " + a;
            return false;
        }
    }
    return true;
}

int runEnv(const std::vector<std::string>& args) {
    bool asJson = false;
    std::vector<std::string> positional;
    bool fromStdin = false;
    std::string value;
    bool hasValue = false;
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--json") asJson = true;
        else if (a == "--stdin") fromStdin = true;
        else if (a == "--value") {
            if (i + 1 >= args.size()) {
                std::cerr << "arestrix-cli env: faltou valor para --value\n";
                return kExitUsage;
            }
            value = args[++i];
            hasValue = true;
        } else if (a == "--help" || a == "-h") {
            std::cout << "arestrix-cli env set|reset|list|check\n"
                         "  env set NOME [--stdin | --value VALOR]\n"
                         "  env reset NOME\n"
                         "  env list\n"
                         "  env check NOME...\n";
            return 0;
        } else if (a.rfind("--", 0) == 0) {
            std::cerr << "arestrix-cli env: opcao desconhecida: " << a << "\n";
            return kExitUsage;
        } else {
            positional.push_back(a);
        }
    }
    if (positional.empty()) {
        std::cerr << "arestrix-cli env: informe set, reset, list ou check\n";
        return kExitUsage;
    }
    const std::string cmd = positional[0];

    if (cmd == "list") {
        const auto names = platform::listUserEnvNames();
        if (asJson) {
            json out{{"ok", true}, {"keys", json::array()}};
            for (const auto& name : names) out["keys"].push_back(name);
            std::cout << out.dump() << "\n";
        } else {
            for (const auto& name : names) std::cout << name << "\n";
        }
        return 0;
    }

    if (cmd == "check") {
        if (positional.size() < 2) {
            std::cerr << "arestrix-cli env check: informe ao menos um NOME\n";
            return kExitUsage;
        }
        json out{{"ok", true}, {"present", json::array()}, {"missing", json::array()}};
        for (size_t i = 1; i < positional.size(); ++i) {
            const std::string& name = positional[i];
            if (!validEnvName(name)) {
                out["ok"] = false;
                out["missing"].push_back(name);
                continue;
            }
            if (persistedOrProcessEnv(name).empty()) {
                out["ok"] = false;
                out["missing"].push_back(name);
            } else {
                out["present"].push_back(name);
            }
        }
        if (asJson) {
            std::cout << out.dump() << "\n";
        } else {
            for (const auto& name : out["present"]) std::cout << "OK   " << name.get<std::string>() << "\n";
            for (const auto& name : out["missing"]) std::cerr << "AUSENTE " << name.get<std::string>() << "\n";
        }
        return out.value("ok", false) ? 0 : kExitPreflight;
    }

    if (cmd == "set" || cmd == "reset" || cmd == "unset") {
        if (positional.size() < 2) {
            std::cerr << "arestrix-cli env " << cmd << ": informe o NOME\n";
            return kExitUsage;
        }
        const std::string name = positional[1];
        if (!validEnvName(name)) {
            std::cerr << "arestrix-cli env: nome invalido: " << name << "\n";
            return kExitUsage;
        }
        if (cmd == "reset" || cmd == "unset") {
            const bool ok = platform::clearUserEnv(name);
            if (asJson) std::cout << json{{"ok", ok}, {"key", name}, {"reset", true}}.dump() << "\n";
            else std::cout << (ok ? "removida: " : "falha ao remover: ") << name << "\n";
            return ok ? 0 : kExitRuntime;
        }
        if (!hasValue) {
            // --stdin e o caminho padrao quando --value nao e informado.
            (void)fromStdin;
            std::ostringstream ss;
            ss << std::cin.rdbuf();
            value = trimTrailingNewlines(ss.str());
        }
        if (value.empty()) {
            std::cerr << "arestrix-cli env set: valor vazio (use --stdin ou --value)\n";
            return kExitUsage;
        }
        const bool ok = platform::setUserEnv(name, value);
        if (asJson) std::cout << json{{"ok", ok}, {"key", name}, {"stored", ok}}.dump() << "\n";
        else std::cout << (ok ? "gravada: " : "falha ao gravar: ") << name << "\n";
        return ok ? 0 : kExitRuntime;
    }

    std::cerr << "arestrix-cli env: comando desconhecido: " << cmd << "\n";
    return kExitUsage;
}

int runDoctor(const std::vector<std::string>& args) {
    Options opt;
    std::string parseError;
    if (!parseOptions(args, 1, opt, parseError)) {
        std::cerr << "arestrix-cli doctor: " << parseError << "\n";
        return kExitUsage;
    }
    if (opt.help) {
        std::cout << "arestrix-cli doctor [--project <pasta>] [--root <pasta>] [--json] [--ci]\n";
        return 0;
    }
    if (opt.ci) opt.json = true;

    fs::path root = opt.root.empty() ? fs::current_path() : fs::absolute(opt.root);
    if (!opt.project.empty()) {
        ProjectPaths project = resolveProject(opt.project);
        if (!project.ok) {
            if (opt.json) std::cout << json{{"ok", false}, {"error", project.error}}.dump() << "\n";
            else std::cerr << "arestrix-cli doctor: " << project.error << "\n";
            return kExitConfig;
        }
        root = project.root;
    }

    json checks = json::array();
    auto add = [&](const std::string& name, bool ok, bool critical, const std::string& detail) {
        checks.push_back(json{{"name", name}, {"ok", ok}, {"critical", critical}, {"detail", detail}});
    };

    std::error_code ec;
    add("root", fs::is_directory(root, ec), true, root.string());
    const auto runtime = build::locateRuntime();
    add("runtime", runtime.ok, true, runtime.ok ? runtime.home.string() : runtime.error);
    const auto toolchain = build::detectToolchain();
    add("toolchain", toolchain.kind != build::Toolchain::Kind::None, true, toolchain.description);

    const std::vector<std::string> providerKeys = {
        "DEEPSEEK_API_KEY", "OPENAI_API_KEY", "ANTHROPIC_API_KEY", "GEMINI_API_KEY",
        "GROQ_API_KEY", "MISTRAL_API_KEY", "JEV_API_KEY", "LOCAL_LLM_API_KEY"
    };
    bool anyProvider = false;
    for (const auto& key : providerKeys) {
        const bool present = !persistedOrProcessEnv(key).empty();
        anyProvider = anyProvider || present;
        add("env:" + key, present, false, present ? "presente" : "ausente");
    }
    add("provider-key", anyProvider, false, anyProvider ? "ao menos uma chave de provedor encontrada" : "nenhuma chave de provedor encontrada");
    for (const char* key : {"KEENABLE_API", "ARESTRIX_AI_GATEWAY_URL", "ARESTRIX_AI_GATEWAY_KEY"}) {
        const bool present = !persistedOrProcessEnv(key).empty();
        add(std::string("env:") + key, present, false, present ? "presente" : "ausente");
    }

    bool ok = true;
    for (const auto& check : checks) {
        if (check.value("critical", false) && !check.value("ok", false)) ok = false;
    }
    if (opt.json) {
        std::cout << json{{"ok", ok}, {"root", root.string()}, {"checks", checks}}.dump() << "\n";
    } else {
        for (const auto& check : checks) {
            const bool passed = check.value("ok", false);
            const bool critical = check.value("critical", false);
            std::cout << (passed ? "OK    " : (critical ? "FALHA " : "AVISO "))
                      << check.value("name", std::string()) << "  "
                      << check.value("detail", std::string()) << "\n";
        }
        std::cout << (ok ? "doctor: OK\n" : "doctor: FALHOU\n");
    }
    return ok ? 0 : kExitPreflight;
}

std::string sqliteText(sqlite3_stmt* stmt, int index) {
    const unsigned char* p = sqlite3_column_text(stmt, index);
    return p ? reinterpret_cast<const char*>(p) : std::string();
}

int runMemory(const std::vector<std::string>& args) {
    if (args.size() < 2 || args[1] == "--help" || args[1] == "-h") {
        std::cout << "arestrix-cli memory report [--project <pasta>] [--root <pasta>] [--db <arquivo>] [--json]\n"
                     "arestrix-cli memory brief --project <pasta> [--task-type T] [--intent texto] [--theme T] [--budget N] [--item ID] [--json]\n"
                     "arestrix-cli memory route --pipeline <grafo> --task-type T --project <pasta> [--json]\n"
                     "arestrix-cli memory report --recurrence [--since <data>] [--min-verdict-rate N] [--min-citation-rate N] [--min-executions N] [--min-distinct-inputs N] [--min-reuse-rate N] [--json]\n"
                     "arestrix-cli memory prune  --project <pasta> [--days N] [--db <arquivo>] [--json]\n"
                     "arestrix-cli memory purge  --project <pasta> [--keep-audit] [--drop-tombstones] [--db <arquivo>] [--json]\n"
                     "arestrix-cli memory proposals list|accept|reject [id] --project <pasta> [--status pending|all] [--reason texto] [--json]\n"
                     "arestrix-cli memory embeddings status|test --project <pasta> [--model M] [--base-url URL] [--enable] [--sample texto] [--json]\n"
                     "arestrix-cli memory health --project <pasta> [--json]\n"
                     "arestrix-cli memory doctor --project <pasta> [--repair-overlaps] [--list-multi-closures] [--json]\n"
                     "arestrix-cli memory reopen --edge <id> --reason <texto> --project <pasta> [--json]\n"
                     "arestrix-cli memory reindex --project <pasta> [--model M] [--base-url URL] [--force] [--json]\n"
                     "arestrix-cli memory consolidate --project <pasta> [--dormant-days N] [--no-decay] [--no-dedup] [--no-generalize] [--json]\n"
                     "arestrix-cli memory workspace init|status --project <pasta> [--workspace-id ID] [--json]\n"
                     "arestrix-cli memory state list|declare|get|set --project <pasta> [--key K] [--scope project|task_type|item] [--schema JSON] [--value JSON] [--expected N] [--item ID] [--task-type T] [--max-bytes N] [--ttl N] [--mode replace|versioned] [--keep N] [--json]\n"
                     "arestrix-cli memory trace show <run> <no> --project <pasta> [--json]\n"
                     "arestrix-cli memory claims extract --project <pasta> [--max-passages N] [--json]\n"
                     "arestrix-cli memory forget (--source-version ID | --source URI) [--all-versions] [--async] [--dry-run] [--vacuum] [--reason texto] --project <pasta> [--json]\n"
                     "arestrix-cli memory sources ingest --path <arquivo-ou-pasta> [--allow-forgotten] --project <pasta> [--json]\n"
                     "arestrix-cli memory paths list|show|retire [id] --project <pasta> [--state S] [--json]\n"
                     "arestrix-cli memory utility status|seed|rebuild|rekey --project <pasta> [--json]\n"
                     "arestrix-cli memory audit-credit [--status S] [--report] [--run] [--dry-run] --project <pasta> [--json]\n"
                     "arestrix-cli memory validator-audit [status|record] [--validator V] [--trace T] [--reviewer R] [--verdict accepted|rejected] --project <pasta> [--json]\n"
                     "arestrix-cli memory bridges detect --project <pasta> [--max-proposals N] [--max-per-entity N] [--json]\n"
                     "arestrix-cli memory ab validate|order|report --suite <arquivo> [--observations <arquivo>] [--repetitions N] [--seed N] [--json]\n"
                     "arestrix-cli memory ab run --suite <arquivo> --pipeline <grafo> --node <vertice> [--repetitions N] [--seed N] [--root <pasta>] [--db <arquivo>] [--json]\n"
                     "arestrix-cli memory promote --project <pasta> --kind lesson|fact|playbook --id ID --evidence texto [--workspace-id ID] [--json]\n"
                     "arestrix-cli memory unpromote --project <pasta> --id <playbook-id> [--reason texto] [--json]\n";
        return args.size() < 2 ? kExitUsage : 0;
    }
    const std::string command = args[1];
    if (command != "report" && command != "prune" && command != "purge" && command != "proposals" &&
        command != "brief" && command != "route" &&
        command != "embeddings" && command != "health" && command != "reindex" &&
        command != "consolidate" && command != "workspace" && command != "state" &&
        command != "ab" && command != "trace" && command != "claims" &&
        command != "paths" && command != "bridges" && command != "promote" &&
        command != "unpromote" && command != "doctor" && command != "reopen" &&
        command != "forget" && command != "sources" && command != "utility" &&
        command != "audit-credit" && command != "validator-audit") {
        std::cerr << "arestrix-cli memory: comando desconhecido: " << command << "\n";
        return kExitUsage;
    }

    std::string proposalAction;
    std::string proposalId;
    std::string embeddingAction;
    std::string sourceAction;
    std::string traceRun;
    std::string traceNode;
    std::string pathId;
    std::string utilityAction;
    std::string validatorAuditAction;
    size_t optionStart = 2;
    if (command == "proposals") {
        if (args.size() < 3) {
            std::cerr << "arestrix-cli memory proposals: informe list|accept|reject\n";
            return kExitUsage;
        }
        proposalAction = args[2];
        optionStart = 3;
        if (proposalAction == "accept" || proposalAction == "reject") {
            if (args.size() < 4) {
                std::cerr << "arestrix-cli memory proposals " << proposalAction << ": informe o id\n";
                return kExitUsage;
            }
            proposalId = args[3];
            optionStart = 4;
        } else if (proposalAction != "list") {
            std::cerr << "arestrix-cli memory proposals: acao desconhecida: " << proposalAction << "\n";
            return kExitUsage;
        }
    } else if (command == "embeddings") {
        if (args.size() < 3) {
            std::cerr << "arestrix-cli memory embeddings: informe status|test\n";
            return kExitUsage;
        }
        embeddingAction = args[2];
        if (embeddingAction != "status" && embeddingAction != "test") {
            std::cerr << "arestrix-cli memory embeddings: acao desconhecida: " << embeddingAction << "\n";
            return kExitUsage;
        }
        optionStart = 3;
    } else if (command == "sources") {
        if (args.size() < 3) {
            std::cerr << "arestrix-cli memory sources: informe ingest\n";
            return kExitUsage;
        }
        sourceAction = args[2];
        if (sourceAction != "ingest") {
            std::cerr << "arestrix-cli memory sources: acao desconhecida: " << sourceAction << "\n";
            return kExitUsage;
        }
        optionStart = 3;
    } else if (command == "workspace") {
        if (args.size() < 3) {
            std::cerr << "arestrix-cli memory workspace: informe init|status\n";
            return kExitUsage;
        }
        embeddingAction = args[2];
        if (embeddingAction != "init" && embeddingAction != "status") {
            std::cerr << "arestrix-cli memory workspace: acao desconhecida: " << embeddingAction << "\n";
            return kExitUsage;
        }
        optionStart = 3;
    } else if (command == "state") {
        if (args.size() < 3) {
            std::cerr << "arestrix-cli memory state: informe list|declare|get|set\n";
            return kExitUsage;
        }
        embeddingAction = args[2];
        if (embeddingAction != "list" && embeddingAction != "declare" &&
            embeddingAction != "get" && embeddingAction != "set") {
            std::cerr << "arestrix-cli memory state: acao desconhecida: " << embeddingAction << "\n";
            return kExitUsage;
        }
        optionStart = 3;
    } else if (command == "trace") {
        if (args.size() < 3 || args[2] != "show") {
            std::cerr << "arestrix-cli memory trace: informe show <run> <no>\n";
            return kExitUsage;
        }
        if (args.size() < 5) {
            std::cerr << "arestrix-cli memory trace show: informe <run> e <no>\n";
            return kExitUsage;
        }
        embeddingAction = args[2];
        traceRun = args[3];
        traceNode = args[4];
        optionStart = 5;
    } else if (command == "claims") {
        if (args.size() < 3 || args[2] != "extract") {
            std::cerr << "arestrix-cli memory claims: informe extract\n";
            return kExitUsage;
        }
        embeddingAction = args[2];
        optionStart = 3;
    } else if (command == "utility") {
        if (args.size() < 3) {
            std::cerr << "arestrix-cli memory utility: informe status|seed|rebuild\n";
            return kExitUsage;
        }
        utilityAction = args[2];
        if (utilityAction != "status" && utilityAction != "seed" &&
            utilityAction != "rebuild" && utilityAction != "rekey") {
            std::cerr << "arestrix-cli memory utility: acao desconhecida: "
                      << utilityAction << "\n";
            return kExitUsage;
        }
        optionStart = 3;
    } else if (command == "validator-audit") {
        if (args.size() > 2 && (args[2] == "status" || args[2] == "record")) {
            validatorAuditAction = args[2];
            optionStart = 3;
        }
    } else if (command == "paths") {
        if (args.size() < 3) {
            std::cerr << "arestrix-cli memory paths: informe list|show|retire\n";
            return kExitUsage;
        }
        embeddingAction = args[2];
        if (embeddingAction != "list" && embeddingAction != "show" &&
            embeddingAction != "retire") {
            std::cerr << "arestrix-cli memory paths: acao desconhecida: " << embeddingAction << "\n";
            return kExitUsage;
        }
        if (embeddingAction != "list") {
            if (args.size() < 4) {
                std::cerr << "arestrix-cli memory paths " << embeddingAction << ": informe o id\n";
                return kExitUsage;
            }
            pathId = args[3];
            optionStart = 4;
        } else {
            optionStart = 3;
        }
    } else if (command == "bridges") {
        if (args.size() < 3 || args[2] != "detect") {
            std::cerr << "arestrix-cli memory bridges: informe detect\n";
            return kExitUsage;
        }
        embeddingAction = args[2];
        optionStart = 3;
    } else if (command == "ab") {
        if (args.size() < 3) {
            std::cerr << "arestrix-cli memory ab: informe validate|order|report|run\n";
            return kExitUsage;
        }
        embeddingAction = args[2];
        if (embeddingAction != "validate" && embeddingAction != "order" &&
            embeddingAction != "report" && embeddingAction != "run") {
            std::cerr << "arestrix-cli memory ab: acao desconhecida: " << embeddingAction << "\n";
            return kExitUsage;
        }
        optionStart = 3;
    }

    Options opt;
    fs::path dbPath;
    std::string parseError;
    int days = -1;
    bool keepAudit = false;
    bool dropTombstones = false;
    bool repairOverlaps = false;
    bool listMultiClosures = false;
    std::string reopenEdgeId;
    std::string status = "pending";
    std::string reason;
    std::string embeddingModel;
    std::string embeddingBaseUrl;
    std::string embeddingSample;
    bool forceEmbeddings = false;
    bool embeddingEnabled = false;
    int dormantDays = -1;
    bool noDecay = false;
    bool noDedup = false;
    bool noGeneralize = false;
    bool noConflicts = false;
    bool noExpire = false;
    std::string workspaceId;
    std::string promoteKind;
    std::string promoteId;
    std::string promoteEvidence;
    std::string stateKey;
    std::string stateScope = "project";
    std::string stateSchema = "{}";
    std::string stateValue;
    std::string stateItem;
    std::string stateTaskType;
    long long stateMaxBytes = 16384;
    long long stateTtl = 0;
    long long stateKeep = 5;
    std::string stateMode = "replace";
    bool stateHasExpected = false;
    long long stateExpected = 0;
    // E10: marco de recorrencia.
    bool recurrence = false;
    std::string recurrenceSince;
    double minVerdictRate = 0.70;
    double minCitationRate = 0.30;
    double minReuseRate = 0.20;
    long long minExecutions = 5;
    long long minDistinctInputs = 3;
    size_t claimsMaxPassages = 10;
    std::string forgetSourceVersion;
    std::string forgetUri;
    std::string sourcePath;
    bool allowForgotten = false;
    bool forgetAllVersions = false;
    bool forgetAsync = false;
    bool forgetDryRun = false;
    bool forgetVacuum = false;
    size_t bridgeMaxProposals = 5;
    size_t bridgeMaxPerEntity = 1;
    std::string pathState;
    std::string abSuitePath;
    std::string abObservationsPath;
    fs::path abPipelinePath;
    std::string abNodeId;
    int abRepetitions = 3;
    long long abSeed = 42;
    std::string auditStatusFilter;
    bool auditReport = false;
    bool auditRun = false;
    std::string validatorAuditValidator;
    std::string validatorAuditTrace;
    std::string validatorAuditReviewer;
    std::string validatorAuditVerdict;
    std::string briefIntent;
    long long briefBudget = 4000;
    std::vector<std::string> briefThemes;
    for (size_t i = optionStart; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--json") opt.json = true;
        else if (a == "--keep-audit") keepAudit = true;
        else if (a == "--drop-tombstones") dropTombstones = true;
        else if (a == "--repair-overlaps") repairOverlaps = true;
        else if (a == "--list-multi-closures") listMultiClosures = true;
        else if (a == "--edge") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --edge\n"; return kExitUsage; }
            reopenEdgeId = args[++i];
        }
        else if (a == "--days") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --days\n"; return kExitUsage; }
            try { days = std::stoi(args[++i]); } catch (...) { std::cerr << "--days invalido\n"; return kExitUsage; }
        }
        else if (a == "--dormant-days") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --dormant-days\n"; return kExitUsage; }
            try { dormantDays = std::stoi(args[++i]); } catch (...) { std::cerr << "--dormant-days invalido\n"; return kExitUsage; }
        }
        else if (a == "--no-decay") {
            noDecay = true;
        }
        else if (a == "--no-dedup") {
            noDedup = true;
        }
        else if (a == "--no-generalize") {
            noGeneralize = true;
        }
        else if (a == "--no-conflicts") {
            noConflicts = true;
        }
        else if (a == "--no-expire") {
            noExpire = true;
        }
        else if (a == "--workspace-id") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --workspace-id\n"; return kExitUsage; }
            workspaceId = args[++i];
        }
        else if (a == "--kind") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --kind\n"; return kExitUsage; }
            promoteKind = args[++i];
        }
        else if (a == "--id") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --id\n"; return kExitUsage; }
            promoteId = args[++i];
        }
        else if (a == "--evidence") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --evidence\n"; return kExitUsage; }
            promoteEvidence = args[++i];
        }
        else if (a == "--key") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --key\n"; return kExitUsage; }
            stateKey = args[++i];
        }
        else if (a == "--scope") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --scope\n"; return kExitUsage; }
            stateScope = args[++i];
        }
        else if (a == "--schema") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --schema\n"; return kExitUsage; }
            stateSchema = args[++i];
        }
        else if (a == "--value") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --value\n"; return kExitUsage; }
            stateValue = args[++i];
        }
        else if (a == "--item") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --item\n"; return kExitUsage; }
            stateItem = args[++i];
        }
        else if (a == "--task-type") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --task-type\n"; return kExitUsage; }
            stateTaskType = args[++i];
        }
        else if (a == "--intent") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --intent\n"; return kExitUsage; }
            briefIntent = args[++i];
        }
        else if (a == "--theme") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --theme\n"; return kExitUsage; }
            briefThemes.push_back(args[++i]);
        }
        else if (a == "--budget") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --budget\n"; return kExitUsage; }
            try { briefBudget = std::stoll(args[++i]); } catch (...) { std::cerr << "--budget invalido\n"; return kExitUsage; }
        }
        else if (a == "--max-bytes") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --max-bytes\n"; return kExitUsage; }
            try { stateMaxBytes = std::stoll(args[++i]); } catch (...) { std::cerr << "--max-bytes invalido\n"; return kExitUsage; }
        }
        else if (a == "--ttl") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --ttl\n"; return kExitUsage; }
            try { stateTtl = std::stoll(args[++i]); } catch (...) { std::cerr << "--ttl invalido\n"; return kExitUsage; }
        }
        else if (a == "--keep") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --keep\n"; return kExitUsage; }
            try { stateKeep = std::stoll(args[++i]); } catch (...) { std::cerr << "--keep invalido\n"; return kExitUsage; }
        }
        else if (a == "--mode") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --mode\n"; return kExitUsage; }
            stateMode = args[++i];
        }
        else if (a == "--expected") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --expected\n"; return kExitUsage; }
            try { stateExpected = std::stoll(args[++i]); stateHasExpected = true; } catch (...) { std::cerr << "--expected invalido\n"; return kExitUsage; }
        }
        else if (a == "--recurrence") {
            recurrence = true;
        }
        else if (a == "--since") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --since\n"; return kExitUsage; }
            recurrenceSince = args[++i];
        }
        else if (a == "--min-verdict-rate") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --min-verdict-rate\n"; return kExitUsage; }
            try { minVerdictRate = std::stod(args[++i]); } catch (...) { std::cerr << "--min-verdict-rate invalido\n"; return kExitUsage; }
        }
        else if (a == "--min-citation-rate") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --min-citation-rate\n"; return kExitUsage; }
            try { minCitationRate = std::stod(args[++i]); } catch (...) { std::cerr << "--min-citation-rate invalido\n"; return kExitUsage; }
        }
        else if (a == "--min-reuse-rate") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --min-reuse-rate\n"; return kExitUsage; }
            try { minReuseRate = std::stod(args[++i]); } catch (...) { std::cerr << "--min-reuse-rate invalido\n"; return kExitUsage; }
        }
        else if (a == "--min-executions") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --min-executions\n"; return kExitUsage; }
            try { minExecutions = std::stoll(args[++i]); } catch (...) { std::cerr << "--min-executions invalido\n"; return kExitUsage; }
        }
        else if (a == "--min-distinct-inputs") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --min-distinct-inputs\n"; return kExitUsage; }
            try { minDistinctInputs = std::stoll(args[++i]); } catch (...) { std::cerr << "--min-distinct-inputs invalido\n"; return kExitUsage; }
        }
        else if (a == "--max-passages") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --max-passages\n"; return kExitUsage; }
            try {
                claimsMaxPassages = static_cast<size_t>(std::max<long long>(1, std::min<long long>(100, std::stoll(args[++i]))));
            } catch (...) { std::cerr << "--max-passages invalido\n"; return kExitUsage; }
        }
        else if (a == "--max-proposals") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --max-proposals\n"; return kExitUsage; }
            try {
                bridgeMaxProposals = static_cast<size_t>(std::max<long long>(1, std::min<long long>(1000, std::stoll(args[++i]))));
            } catch (...) { std::cerr << "--max-proposals invalido\n"; return kExitUsage; }
        }
        else if (a == "--max-per-entity") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --max-per-entity\n"; return kExitUsage; }
            try {
                bridgeMaxPerEntity = static_cast<size_t>(std::max<long long>(1, std::min<long long>(100, std::stoll(args[++i]))));
            } catch (...) { std::cerr << "--max-per-entity invalido\n"; return kExitUsage; }
        }
        else if (a == "--suite") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --suite\n"; return kExitUsage; }
            abSuitePath = args[++i];
        }
        else if (a == "--observations") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --observations\n"; return kExitUsage; }
            abObservationsPath = args[++i];
        }
        else if (a == "--pipeline") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --pipeline\n"; return kExitUsage; }
            abPipelinePath = args[++i];
        }
        else if (a == "--node") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --node\n"; return kExitUsage; }
            abNodeId = args[++i];
        }
        else if (a == "--repetitions") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --repetitions\n"; return kExitUsage; }
            try { abRepetitions = std::stoi(args[++i]); } catch (...) { std::cerr << "--repetitions invalido\n"; return kExitUsage; }
        }
        else if (a == "--seed") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --seed\n"; return kExitUsage; }
            try { abSeed = std::stoll(args[++i]); } catch (...) { std::cerr << "--seed invalido\n"; return kExitUsage; }
        }
        else if (a == "--status") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --status\n"; return kExitUsage; }
            status = args[++i];
            auditStatusFilter = status;
            if (status == "all") { status.clear(); auditStatusFilter.clear(); }
        }
        else if (a == "--report") {
            auditReport = true;
        }
        else if (a == "--run") {
            auditRun = true;
        }
        else if (a == "--validator") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --validator\n"; return kExitUsage; }
            validatorAuditValidator = args[++i];
        }
        else if (a == "--trace") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --trace\n"; return kExitUsage; }
            validatorAuditTrace = args[++i];
        }
        else if (a == "--reviewer") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --reviewer\n"; return kExitUsage; }
            validatorAuditReviewer = args[++i];
        }
        else if (a == "--verdict") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --verdict\n"; return kExitUsage; }
            validatorAuditVerdict = args[++i];
        }
        else if (a == "--state") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --state\n"; return kExitUsage; }
            pathState = args[++i];
        } else if (a == "--source-version") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --source-version\n"; return kExitUsage; }
            forgetSourceVersion = args[++i];
        } else if (a == "--source") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --source\n"; return kExitUsage; }
            forgetUri = args[++i];
        } else if (a == "--path") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --path\n"; return kExitUsage; }
            sourcePath = args[++i];
        } else if (a == "--allow-forgotten") {
            allowForgotten = true;
        } else if (a == "--all-versions") {
            forgetAllVersions = true;
        } else if (a == "--async") {
            forgetAsync = true;
        } else if (a == "--dry-run") {
            forgetDryRun = true;
        } else if (a == "--vacuum") {
            forgetVacuum = true;
        } else if (a == "--reason") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --reason\n"; return kExitUsage; }
            reason = args[++i];
        } else if (a == "--model") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --model\n"; return kExitUsage; }
            embeddingModel = args[++i];
        } else if (a == "--base-url") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --base-url\n"; return kExitUsage; }
            embeddingBaseUrl = args[++i];
        } else if (a == "--sample") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --sample\n"; return kExitUsage; }
            embeddingSample = args[++i];
        } else if (a == "--force") {
            forceEmbeddings = true;
        } else if (a == "--enable") {
            embeddingEnabled = true;
        }
        else if (a == "--project") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --project\n"; return kExitUsage; }
            opt.project = args[++i];
        } else if (a == "--root") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --root\n"; return kExitUsage; }
            opt.root = args[++i];
        } else if (a == "--db") {
            if (i + 1 >= args.size()) { std::cerr << "faltou --db\n"; return kExitUsage; }
            dbPath = args[++i];
        } else {
            parseError = "opcao desconhecida: " + a;
        }
    }
    if (!parseError.empty()) {
        std::cerr << "arestrix-cli memory: " << parseError << "\n";
        return kExitUsage;
    }

    fs::path root = opt.root.empty() ? fs::current_path() : fs::absolute(opt.root);
    std::string projectId = "default";
    if (!opt.project.empty()) {
        ProjectPaths project = resolveProject(opt.project);
        if (!project.ok) {
            std::cerr << "arestrix-cli memory: " << project.error << "\n";
            return kExitConfig;
        }
        root = project.root;
        projectId = project.projectId;
    } else {
        const fs::path manifest = root / "arestrix.project.json";
        std::error_code manifestEc;
        if (fs::is_regular_file(manifest, manifestEc)) {
            json manifestJson;
            std::string manifestError;
            if (readJsonFile(manifest, manifestJson, manifestError)) {
                projectId = manifestJson.value("projectId", std::string("default"));
                if (days < 0 && manifestJson.contains("globalDefaults") &&
                    manifestJson["globalDefaults"].is_object() &&
                    manifestJson["globalDefaults"].contains("memory") &&
                    manifestJson["globalDefaults"]["memory"].is_object()) {
                    days = manifestJson["globalDefaults"]["memory"].value("retentionDays", 180);
                }
            }
        }
    }
    if (command != "report" && opt.project.empty() && projectId == "default") {
        std::cerr << "arestrix-cli memory " << command
                  << ": informe --project ou --root com arestrix.project.json\n";
        return kExitConfig;
    }
    if (days < 0) {
        const fs::path manifest = root / "arestrix.project.json";
        std::error_code manifestEc;
        if (fs::is_regular_file(manifest, manifestEc)) {
            json manifestJson;
            std::string manifestError;
            if (readJsonFile(manifest, manifestJson, manifestError) &&
                manifestJson.contains("globalDefaults") && manifestJson["globalDefaults"].is_object() &&
                manifestJson["globalDefaults"].contains("memory") &&
                manifestJson["globalDefaults"]["memory"].is_object()) {
                days = manifestJson["globalDefaults"]["memory"].value("retentionDays", 180);
            }
        }
    }
    json memorySettings = json::object();
    {
        const fs::path manifest = root / "arestrix.project.json";
        std::error_code manifestEc;
        if (fs::is_regular_file(manifest, manifestEc)) {
            json manifestJson;
            std::string manifestError;
            if (readJsonFile(manifest, manifestJson, manifestError) &&
                manifestJson.contains("globalDefaults") && manifestJson["globalDefaults"].is_object() &&
                manifestJson["globalDefaults"].contains("memory") &&
                manifestJson["globalDefaults"]["memory"].is_object()) {
                memorySettings = manifestJson["globalDefaults"]["memory"];
            }
        }
    }
    if (command == "ab") {
        if (abSuitePath.empty()) {
            std::cerr << "arestrix-cli memory ab: informe --suite\n";
            return kExitUsage;
        }
        taskforge::Json suite;
        std::string error;
        if (!readJsonFile(fs::path(abSuitePath), suite, error)) {
            std::cerr << "Falha ao ler --suite: " << error << "\n";
            return kExitConfig;
        }
        taskforge::Json out;
        if (embeddingAction == "run") {
            if (abPipelinePath.empty() || abNodeId.empty()) {
                std::cerr << "arestrix-cli memory ab run: informe --pipeline e --node\n";
                return kExitUsage;
            }
            return runMemoryAbExecutor(fs::path(abSuitePath), abPipelinePath, abNodeId,
                                       abRepetitions, abSeed, root, projectId, dbPath, opt.json);
        }
        if (embeddingAction == "validate") {
            out = taskforge::memory::MemoryAbProtocol::validateSuite(suite, error);
        } else if (embeddingAction == "order") {
            out = taskforge::memory::MemoryAbProtocol::buildRunOrder(
                suite, abRepetitions, static_cast<uint32_t>(abSeed), error);
        } else {
            if (abObservationsPath.empty()) {
                std::cerr << "arestrix-cli memory ab report: informe --observations\n";
                return kExitUsage;
            }
            taskforge::Json observations;
            if (!readJsonFile(fs::path(abObservationsPath), observations, error)) {
                std::cerr << "Falha ao ler --observations: " << error << "\n";
                return kExitConfig;
            }
            out = taskforge::memory::MemoryAbProtocol::analyze(
                suite, observations, abRepetitions, error);
        }
        if (!error.empty()) out["error"] = error;
        if (opt.json) {
            std::cout << out.dump(2) << "\n";
        } else if (out.value("ok", false)) {
            if (embeddingAction == "validate") {
                std::cout << "Conjunto A/B ok: " << out["tasks"].get<long long>()
                          << " tarefas (12 relevantes, 4 controle, 4 falhas)\n";
            } else if (embeddingAction == "order") {
                std::cout << "Ordem A/B: " << out["order"].size()
                          << " execucoes, " << abRepetitions << " repeticao(oes)\n";
            } else {
                std::cout << "Aprovacao: ON " << out["primary"]["on"].get<double>()
                          << " / OFF " << out["primary"]["off"].get<double>()
                          << " | delta " << out["primary"]["delta"].get<double>()
                          << " IC95 [" << out["primary"]["ciLow"].get<double>()
                          << ", " << out["primary"]["ciHigh"].get<double>() << "]\n";
                std::cout << "Infra excluida: " << out["infraEvents"].get<long long>()
                          << " | tarefas no par: " << out["primary"]["n"].get<long long>() << "\n";
            }
        } else {
            std::cerr << "Falha: " << out.value("error", error) << "\n";
        }
        return out.value("ok", false) ? 0 : kExitConfig;
    }

    if (dbPath.empty()) dbPath = root / ".arestrix" / "memory" / "memory.db";

    if (command != "report" && command != "trace") {
        std::error_code ec;
        if (command != "state" && !fs::is_regular_file(dbPath, ec)) {
            std::cerr << "Banco de memoria nao encontrado: " << dbPath.string() << "\n";
            return kExitConfig;
        }
        auto& memory = taskforge::memory::MemoryService::getInstance();
        memory.closeProject(projectId);
        if (!memory.configure(projectId, true, dbPath.string())) {
            std::cerr << "Falha ao abrir o banco de memoria: " << dbPath.string() << "\n";
            return kExitConfig;
        }

        if (command == "utility") {
            taskforge::Json out;
            if (utilityAction == "seed") out = memory.seedLegacyCredit(projectId);
            else if (utilityAction == "rebuild") out = memory.rebuildUtility(projectId);
            else if (utilityAction == "rekey") out = memory.rekeyCreditItems(projectId);
            else out = memory.creditSummary(projectId);
            std::cout << out.dump(2) << "\n";
            return out.value("ok", false) ? 0 : kExitConfig;
        }

        if (command == "brief") {
            const taskforge::Json settings = memorySettings.is_object()
                ? memorySettings : taskforge::Json::object();
            memory.configurePathServing(
                projectId, taskforge::memory::pathServingConfigFromJson(settings));
            memory.configureTraversal(
                projectId, taskforge::memory::traversalConfigFromJson(settings));
            taskforge::memory::MemoryBriefInfo info;
            const std::string itemId = stateItem.empty() ? "pipeline" : stateItem;
            const std::string brief = memory.buildBrief(
                projectId, itemId, briefThemes, {},
                static_cast<size_t>(std::max<long long>(0, briefBudget)),
                true, false, &info, stateTaskType, briefIntent);
            taskforge::Json themes = taskforge::Json::array();
            for (const auto& theme : briefThemes) themes.push_back(theme);
            taskforge::Json out{
                {"ok", true}, {"projectId", projectId},
                {"taskType", stateTaskType}, {"intent", briefIntent},
                {"themes", themes}, {"budget", briefBudget},
                {"brief", brief}, {"chars", static_cast<long long>(brief.size())},
                {"info", taskforge::memory::briefInfoToJson(info)}};
            if (opt.json) {
                std::cout << out.dump(2) << "\n";
            } else {
                const auto infoJson = out["info"];
                std::cout << "Brief: " << brief.size() << " chars | caminhos "
                          << infoJson["pathIds"].size() << " | travessia "
                          << infoJson["traversalIds"].size() << " | licoes "
                          << infoJson["lessonIds"].size() << "\n";
                if (!brief.empty()) std::cout << brief;
            }
            return 0;
        }

        if (command == "route") {
            if (stateTaskType.empty()) {
                std::cerr << "memory route: informe --task-type\n";
                return kExitUsage;
            }
            if (abPipelinePath.empty()) {
                std::cerr << "memory route: informe --pipeline\n";
                return kExitUsage;
            }
            taskforge::Json pipeline;
            std::string pipelineError;
            if (!readJsonFile(abPipelinePath, pipeline, pipelineError)) {
                std::cerr << "Falha ao ler --pipeline: " << pipelineError << "\n";
                return kExitConfig;
            }
            taskforge::Json routing = taskforge::Json::object();
            taskforge::Json model = taskforge::Json::object();
            if (pipeline.contains("metadata") && pipeline["metadata"].is_object()) {
                const auto& metadata = pipeline["metadata"];
                if (metadata.contains("globalDefaults") &&
                    metadata["globalDefaults"].is_object()) {
                    const auto& defaults = metadata["globalDefaults"];
                    if (defaults.contains("routing") && defaults["routing"].is_object()) {
                        routing = defaults["routing"];
                    }
                    if (defaults.contains("model") && defaults["model"].is_object()) {
                        model = defaults["model"];
                    }
                }
            }
            const auto config = taskforge::rt::ModelRouter::configFromJson(routing);
            const auto statsJson = memory.routingStats(projectId, stateTaskType);
            taskforge::rt::RoutingStats stats;
            stats.success = statsJson.value("success", 0LL);
            stats.failure = statsJson.value("failure", 0LL);
            stats.coverage = statsJson.value("coverage", 0.0);
            taskforge::rt::ModelTier executed{
                "current",
                model.value("provider", std::string("deepseek")),
                model.value("model", std::string("deepseek-flash")),
                1.0};
            const auto decision = taskforge::rt::ModelRouter::decide(stats, config, &executed);
            taskforge::Json out{
                {"ok", true}, {"projectId", projectId},
                {"taskType", stateTaskType},
                {"stats", taskforge::Json{{"success", stats.success},
                                          {"failure", stats.failure},
                                          {"coverage", stats.coverage}}},
                {"decision", taskforge::rt::ModelRouter::decisionToJson(decision)}};
            if (opt.json) {
                std::cout << out.dump(2) << "\n";
            } else {
                std::cout << "Rota: " << decision.tier << " | "
                          << decision.provider << "/" << decision.model
                          << " | confianca " << decision.confidence
                          << " | custo " << decision.expectedCost
                          << " | " << decision.reason << "\n";
            }
            return 0;
        }

        if (command == "audit-credit") {
            taskforge::Json out;
            if (auditRun || forgetDryRun) {
                out = memory.auditCredit(projectId,
                    taskforge::Json{{"dryRun", forgetDryRun}});
            } else {
                out = memory.listCreditAudits(projectId, auditStatusFilter, 100);
                out["dryRun"] = false;
            }
            if (auditReport && out.contains("audits") && out["audits"].is_array()) {
                taskforge::Json statuses = taskforge::Json::object();
                for (const auto& audit : out["audits"]) {
                    const std::string s = audit.value("status", std::string());
                    statuses[s] = statuses.value(s, 0LL) + 1;
                }
                out["report"] = taskforge::Json{{"byStatus", statuses},
                                                {"total", out["audits"].size()}};
            }
            std::cout << out.dump(2) << "\n";
            return out.value("ok", false) ? 0 : kExitConfig;
        }

        if (command == "validator-audit") {
            taskforge::Json out;
            if (validatorAuditAction == "record" || !validatorAuditVerdict.empty()) {
                out = memory.recordValidatorAudit(projectId, taskforge::Json{
                    {"validator", validatorAuditValidator},
                    {"traceId", validatorAuditTrace},
                    {"reviewer", validatorAuditReviewer},
                    {"verdict", validatorAuditVerdict}});
            } else {
                out = memory.validatorAuditSummary(projectId, validatorAuditValidator);
            }
            std::cout << out.dump(2) << "\n";
            return out.value("ok", false) ? 0 : kExitConfig;
        }

        if (command == "paths") {
            if (embeddingAction == "list") {
                taskforge::Json out = memory.listPaths(projectId, pathState);
                if (opt.json) {
                    std::cout << out.dump(2) << "\n";
                } else {
                    for (const auto& path : out) {
                        std::cout << path.value("id", std::string()) << " | "
                                  << path.value("taskType", std::string()) << " | "
                                  << path.value("state", std::string()) << " | uses "
                                  << path.value("uses", 0LL) << " | inputs "
                                  << path.value("distinctInputs", 0LL) << " | util "
                                  << path.value("utility", 0.0) << "\n";
                    }
                }
                return 0;
            }
            if (embeddingAction == "show") {
                taskforge::Json out = memory.getPath(projectId, pathId);
                if (out.empty()) {
                    std::cerr << "Caminho nao encontrado: " << pathId << "\n";
                    return kExitConfig;
                }
                std::cout << (opt.json ? out.dump(2) : out.dump(2)) << "\n";
                return 0;
            }
            std::string pathError;
            const bool ok = memory.setPathState(projectId, pathId, "retired", pathError);
            if (!ok) {
                std::cerr << "Falha ao retirar caminho: " << pathError << "\n";
                return kExitConfig;
            }
            if (opt.json) {
                std::cout << taskforge::Json{{"ok", true}, {"pathId", pathId},
                                             {"state", "retired"}}.dump(2) << "\n";
            } else {
                std::cout << "Caminho retirado: " << pathId << "\n";
            }
            return 0;
        }

        if (command == "bridges") {
            taskforge::memory::BridgeOptions options;
            options.maxProposals = bridgeMaxProposals;
            options.maxPerEntity = bridgeMaxPerEntity;
            taskforge::Json out = memory.rebuildBridges(projectId, true, options);
            std::cout << out.dump(2) << "\n";
            return out.value("ok", false) ? 0 : kExitConfig;
        }

        if (command == "claims") {
            std::error_code pipelineEc;
            const fs::path pipelinePath = root / "pipelines" / "main.json";
            if (fs::is_regular_file(pipelinePath, pipelineEc)) {
                taskforge::Json graph;
                std::string graphError;
                if (readJsonFile(pipelinePath, graph, graphError)) {
                    taskforge::assistant::registerStudioClaimAgentsFromGraph(
                        graph, "pipelines/main.json");
                }
            }
            auto config = taskforge::memory::MemoryClaimExtractor::configFromJson(memorySettings);
            if (!config.enabled) {
                std::cerr << "memory.claimExtraction esta desligado\n";
                return kExitConfig;
            }
            taskforge::Json out = memory.extractClaims(projectId, config, claimsMaxPassages);
            out["projectId"] = projectId;
            if (opt.json) {
                std::cout << out.dump(2) << "\n";
            } else if (out.value("ok", false)) {
                std::cout << "Afirmacoes: candidatos " << out.value("candidates", 0LL)
                          << " | extraidos " << out.value("extracted", 0LL)
                          << " | propostas " << out.value("proposed", 0LL)
                          << " | abstencoes " << out.value("abstained", 0LL)
                          << " | falhas " << out.value("failed", 0LL) << "\n";
            } else {
                std::cerr << "Falha na extracao: " << out.value("error", std::string()) << "\n";
            }
            return out.value("ok", false) ? 0 : kExitConfig;
        }

        if (command == "sources") {
            if (sourcePath.empty()) {
                std::cerr << "informe --path\n";
                return kExitUsage;
            }
            const size_t changed = memory.ingestSources(
                projectId, root.string(), {sourcePath}, 524288, 1, allowForgotten);
            taskforge::Json out{{"ok", true},
                                {"command", "sources-ingest"},
                                {"projectId", projectId},
                                {"path", sourcePath},
                                {"changed", static_cast<long long>(changed)},
                                {"allowForgotten", allowForgotten}};
            if (opt.json) std::cout << out.dump(2) << "\n";
            else std::cout << "Fontes ingeridas: " << changed << "\n";
            return 0;
        }

        if (command == "forget") {
            if (forgetSourceVersion.empty() && forgetUri.empty()) {
                std::cerr << "informe --source-version ou --source\n";
                return kExitUsage;
            }
            if (forgetDryRun) {
                taskforge::Json out{{"ok", true},
                                    {"dryRun", true},
                                    {"sourceVersionId", forgetSourceVersion},
                                    {"uri", forgetUri},
                                    {"allVersions", forgetAllVersions}};
                if (opt.json) std::cout << out.dump(2) << "\n";
                else std::cout << "forget: preview " << (forgetUri.empty() ? forgetSourceVersion : forgetUri)
                               << " (nada foi alterado)\n";
                return 0;
            }
            taskforge::memory::MemorySourceSelector selector;
            selector.sourceVersionId = forgetSourceVersion;
            selector.uri = forgetUri;
            selector.allVersions = forgetAllVersions;
            taskforge::Json out = memory.forgetSource(
                projectId, selector,
                reason.empty() ? "user_request" : reason, "cli", forgetAsync, forgetVacuum);
            out["projectId"] = projectId;
            if (opt.json) {
                std::cout << out.dump(2) << "\n";
            } else if (out.value("ok", false)) {
                std::cout << "Forget: fontes=" << out.value("sources", 0LL)
                          << " trechos=" << out.value("passages", 0LL)
                          << " claims=" << out.value("claimsRetracted", 0LL)
                          << " jobs=" << out.value("jobs", 0LL) << "\n";
            } else {
                std::cerr << "Forget falhou: " << out.value("error", std::string()) << "\n";
            }
            return out.value("ok", false) ? 0 : kExitConfig;
        }

        if (command == "health") {
            // E3: visao unica de indexados/pendentes sem reindexar nem escrever.
            auto config = memorySettings.is_object()
                ? taskforge::memory::embeddingConfigFromJson(memorySettings)
                : taskforge::memory::defaultEmbeddingConfig();
            memory.configureEmbeddings(projectId, config);
            taskforge::Json out = memory.embeddingStatus(projectId);
            out["ok"] = true;
            if (opt.json) {
                std::cout << out.dump(2) << "\n";
            } else {
                std::cout << "Memoria: " << out.value("state", std::string("stale"))
                          << " | indexados " << out.value("indexed", 0LL)
                          << " / " << out.value("candidates", 0LL)
                          << " | pendentes " << out.value("pending", 0LL)
                          << " | modelo " << out.value("model", std::string()) << "\n";
            }
            return 0;
        }

        if (command == "reopen") {
            if (reopenEdgeId.empty() || reason.empty()) {
                std::cerr << "arestrix-cli memory reopen: informe --edge e --reason\n";
                return kExitUsage;
            }
            std::string reopenError;
            const bool ok = memory.reopenEdge(projectId, reopenEdgeId, reason, reopenError);
            taskforge::Json out{{"ok", ok}, {"edgeId", reopenEdgeId}, {"error", reopenError}};
            if (opt.json) std::cout << out.dump(2) << "\n";
            else std::cout << (ok ? "reopen: OK\n" : "reopen: FALHOU: " + reopenError + "\n");
            return ok ? 0 : kExitConfig;
        }

        if (command == "doctor") {
            taskforge::Json out = memory.doctor(projectId);
            if (listMultiClosures) out["multiClosures"] = memory.listMultiClosures(projectId);
            if (repairOverlaps) {
                std::string repairError;
                const size_t repaired = memory.repairOverlaps(projectId, repairError);
                out = memory.doctor(projectId);
                out["repair"] = taskforge::Json{{"repaired", static_cast<long long>(repaired)},
                                                {"error", repairError}};
                if (!repairError.empty()) out["ok"] = false;
            }
            if (opt.json) {
                std::cout << out.dump(2) << "\n";
            } else {
                std::cout << (out.value("ok", false) ? "doctor: OK\n" : "doctor: FALHOU\n");
                for (const auto& check : out.value("checks", taskforge::Json::array())) {
                    std::cout << "  " << check.value("status", std::string("?"))
                              << "  " << check.value("id", std::string("?"))
                              << "  violacoes=" << check.value("violations", 0LL) << "\n";
                }
            }
            return out.value("ok", false) ? 0 : kExitConfig;
        }

        if (command == "state") {
            taskforge::Json out = taskforge::Json::object();
            std::string stateError;
            if (embeddingAction == "list") {
                out["ok"] = true;
                out["keys"] = memory.stateKeys(projectId);
            } else if (embeddingAction == "declare") {
                if (stateKey.empty()) {
                    std::cerr << "arestrix-cli memory state declare: informe --key\n";
                    return kExitUsage;
                }
                taskforge::Json schema = taskforge::Json::object();
                try {
                    schema = taskforge::Json::parse(stateSchema);
                } catch (...) {
                    std::cerr << "--schema invalido (JSON)\n";
                    return kExitUsage;
                }
                out["ok"] = memory.declareStateKey(projectId, stateKey, stateScope, schema,
                                                   stateMaxBytes, stateTtl, stateMode,
                                                   stateKeep, stateError);
                out["key"] = stateKey;
            } else if (embeddingAction == "get") {
                if (stateKey.empty()) {
                    std::cerr << "arestrix-cli memory state get: informe --key\n";
                    return kExitUsage;
                }
                out = memory.getState(projectId, stateKey, stateItem, stateTaskType, stateError);
            } else if (embeddingAction == "set") {
                if (stateKey.empty() || stateValue.empty()) {
                    std::cerr << "arestrix-cli memory state set: informe --key e --value\n";
                    return kExitUsage;
                }
                taskforge::Json value;
                try {
                    value = taskforge::Json::parse(stateValue);
                } catch (...) {
                    value = taskforge::Json(stateValue);
                }
                out = memory.setState(projectId, stateKey, stateItem, stateTaskType, value,
                                      stateHasExpected, stateExpected, stateError);
            }
            if (!stateError.empty()) out["error"] = stateError;
            if (opt.json) {
                std::cout << out.dump(2) << "\n";
            } else if (out.value("ok", false)) {
                if (embeddingAction == "list") {
                    std::cout << "Chaves de estado: " << out["keys"].size() << "\n";
                    for (const auto& item : out["keys"]) {
                        std::cout << "  " << item.value("key", std::string())
                                  << " [" << item.value("scopeKind", std::string()) << "]"
                                  << " schema=" << item.value("schemaHash", std::string()).substr(0, 12)
                                  << "\n";
                    }
                } else {
                    std::cout << "OK: " << stateKey
                              << " versao " << out.value("version", 0LL) << "\n";
                }
            } else {
                std::cerr << "Falha: " << out.value("error", stateError) << "\n";
            }
            return out.value("ok", false) ? 0 : kExitConfig;
        }

        if (command == "unpromote") {
            if (promoteId.empty()) {
                std::cerr << "arestrix-cli memory unpromote: informe --id\n";
                return kExitUsage;
            }
            std::string unpromoteError;
            const bool unpromoted = memory.unpromotePlaybook(
                projectId, promoteId, reason.empty() ? "cli" : reason, unpromoteError);
            taskforge::Json out{{"ok", unpromoted}, {"id", promoteId}};
            if (!unpromoteError.empty()) out["error"] = unpromoteError;
            if (opt.json) std::cout << out.dump(2) << "\n";
            else if (unpromoted) std::cout << "Playbook voltou a candidato: " << promoteId << "\n";
            else std::cerr << "Falha: " << unpromoteError << "\n";
            return unpromoted ? 0 : kExitConfig;
        }

        if (command == "consolidate") {
            taskforge::memory::ConsolidationOptions consolidation;
            if (dormantDays >= 0) consolidation.dormantAfterDays = dormantDays;
            consolidation.applyDecay = !noDecay;
            consolidation.deduplicate = !noDedup;
            consolidation.generalize = !noGeneralize;
            consolidation.detectContradictions = !noConflicts;
            consolidation.expireFacts = !noExpire;
            std::string consolidateError;
            auto report = memory.consolidate(projectId, consolidation, consolidateError);
            if (opt.json) {
                std::cout << report.dump(2) << "\n";
            } else {
                std::cout << "Consolidacao: duplicatas=" << report.value("duplicates", 0LL)
                          << " conflitos=" << report.value("contradictions", 0LL)
                          << " expirados=" << report.value("expired", 0LL)
                          << " dormant=" << report.value("dormant", 0LL)
                          << " generalizacoes=" << report.value("generalizations", 0LL)
                          << " erros=" << report.value("errors", 0LL) << "\n";
                if (!consolidateError.empty()) std::cerr << "Erro: " << consolidateError << "\n";
            }
            return report.value("ok", false) ? 0 : kExitConfig;
        }

        if (command == "workspace" || command == "promote") {
            std::string resolvedWorkspace = workspaceId;
            if (resolvedWorkspace.empty()) {
                if (const char* env = ::taskforge::platform::getEnvCStr("ARESTRIX_WORKSPACE_ID"); env && *env) {
                    resolvedWorkspace = env;
                } else {
                    resolvedWorkspace = root.filename().string();
                    if (resolvedWorkspace.empty()) resolvedWorkspace = "default";
                }
            }
            const fs::path workspaceDb = root / ".workspace" / "memory" / "memory.db";

            if (command == "workspace" && embeddingAction == "status") {
                std::error_code ec;
                if (!fs::is_regular_file(workspaceDb, ec)) {
                    json out{{"configured", false}, {"projectId", projectId},
                             {"workspaceId", resolvedWorkspace},
                             {"database", workspaceDb.string()}};
                    std::cout << (opt.json ? out.dump(2) : "Workspace nao configurado: " + workspaceDb.string())
                              << "\n";
                    return 0;
                }
                memory.configureProjectWorkspace(projectId, resolvedWorkspace, workspaceDb.string());
                auto out = memory.workspaceStatus(projectId);
                if (opt.json) {
                    std::cout << out.dump(2) << "\n";
                } else {
                    std::cout << "Workspace: " << out.value("workspaceId", std::string())
                              << " | licoes=" << out.value("lessons", 0LL)
                              << " | playbooks=" << out.value("playbooks", 0LL)
                              << " | arestas=" << out.value("activeEdges", 0LL) << "\n";
                }
                return 0;
            }

            if (command == "workspace") {
                if (!memory.configureProjectWorkspace(projectId, resolvedWorkspace, workspaceDb.string())) {
                    std::cerr << "Falha ao criar workspace: " << workspaceDb.string() << "\n";
                    return kExitConfig;
                }
                auto out = memory.workspaceStatus(projectId);
                if (opt.json) {
                    std::cout << out.dump(2) << "\n";
                } else {
                    std::cout << "Workspace criado: " << workspaceDb.string() << "\n";
                }
                return 0;
            }

            if (promoteKind.empty() || promoteId.empty() || promoteEvidence.empty()) {
                std::cerr << "arestrix-cli memory promote: informe --kind, --id e --evidence\n";
                return kExitUsage;
            }
            std::error_code ec;
            if (!fs::is_regular_file(workspaceDb, ec)) {
                std::cerr << "Workspace nao configurado: " << workspaceDb.string()
                          << " (use memory workspace init)\n";
                return kExitConfig;
            }
            memory.configureProjectWorkspace(projectId, resolvedWorkspace, workspaceDb.string());
            taskforge::Json evidence = taskforge::Json::array(
                {taskforge::Json{{"kind", "manual"}, {"note", promoteEvidence}, {"actor", "cli"}}});
            std::string promoteError;
            const bool ok = memory.promoteToWorkspace(projectId, promoteKind, promoteId,
                                                      evidence, "cli", promoteError);
            if (opt.json) {
                std::cout << json{{"command", "promote-workspace"}, {"projectId", projectId},
                                  {"workspaceId", resolvedWorkspace}, {"kind", promoteKind},
                                  {"id", promoteId}, {"ok", ok}, {"error", promoteError}}.dump(2)
                          << "\n";
            } else if (ok) {
                std::cout << "Memoria " << promoteId << " promovida ao workspace "
                          << resolvedWorkspace << ".\n";
            } else {
                std::cerr << "Falha na promocao: " << promoteError << "\n";
            }
            return ok ? 0 : kExitConfig;
        }

        if (command == "embeddings" || command == "reindex") {
            auto config = memorySettings.is_object()
                ? taskforge::memory::embeddingConfigFromJson(memorySettings)
                : taskforge::memory::defaultEmbeddingConfig();
            config.enabled = config.enabled || embeddingEnabled;
            if (!embeddingModel.empty()) config.model = embeddingModel;
            if (!embeddingBaseUrl.empty()) config.baseUrl = embeddingBaseUrl;
            memory.configureEmbeddings(projectId, config);

            taskforge::Json out = taskforge::Json::object();
            if (command == "embeddings" && embeddingAction == "status") {
                out = memory.embeddingStatus(projectId);
            } else if (command == "embeddings" && embeddingAction == "test") {
                out = memory.testEmbeddings(projectId, embeddingSample);
            } else {
                std::string indexError;
                out = memory.reindexEmbeddings(projectId, forceEmbeddings, indexError);
            }
            const bool ok = out.value("ok", true);
            if (opt.json) {
                std::cout << out.dump(2) << "\n";
            } else if (command == "embeddings" && embeddingAction == "status") {
                std::cout << "Embeddings: " << (out.value("active", false) ? "ativo" : "inativo")
                          << " | modelo " << out.value("model", std::string())
                          << " | endpoint " << out.value("localBaseUrl", std::string()) << "\n"
                          << "Indexados: " << out.value("indexed", 0LL) << " / "
                          << out.value("candidates", 0LL) << " candidatos\n";
            } else if (command == "embeddings") {
                if (ok) {
                    std::cout << "Embeddings OK: " << out.value("model", std::string())
                              << " (" << out.value("dim", 0) << "d) em "
                              << out.value("latencyMs", 0LL) << " ms.\n";
                } else {
                    std::cerr << "Falha nos embeddings: " << out.value("error", std::string()) << "\n";
                }
            } else if (ok) {
                std::cout << "Reindexacao concluida: " << out.value("indexed", 0LL)
                          << " indexados, " << out.value("skipped", 0LL)
                          << " inalterados, " << out.value("failed", 0LL) << " falhas.\n";
            } else {
                std::cerr << "Falha na reindexacao: " << out.value("error", std::string()) << "\n";
            }
            return ok ? 0 : kExitConfig;
        }

        if (command == "proposals") {
            std::string proposalError;
            if (proposalAction == "list") {
                auto list = memory.listProposals(projectId, status, 100);
                if (opt.json) {
                    std::cout << json{{"command", "proposals-list"}, {"projectId", projectId}, {"proposals", list}}.dump(2) << "\n";
                } else if (list.empty()) {
                    std::cout << "Nenhuma proposta " << (status.empty() ? "registrada" : status) << ".\n";
                } else {
                    for (const auto& proposal : list) {
                        std::cout << proposal.value("id", std::string()) << " | "
                                  << proposal.value("kind", std::string()) << " | "
                                  << proposal.value("status", std::string()) << " | confianca "
                                  << proposal.value("confidence", 0.0) << " | "
                                  << proposal.value("payloadJson", std::string()) << "\n";
                    }
                }
                return 0;
            }
            std::string promotedId;
            bool ok = proposalAction == "accept"
                ? memory.promoteProposal(projectId, proposalId, "cli", proposalError, &promotedId)
                : memory.rejectProposal(projectId, proposalId, "cli", reason, proposalError);
            if (opt.json) {
                std::cout << json{{"command", "proposals-" + proposalAction}, {"projectId", projectId},
                                  {"id", proposalId}, {"ok", ok}, {"promotedId", promotedId},
                                  {"error", proposalError}}.dump(2) << "\n";
            } else if (ok) {
                std::cout << "Proposta " << proposalId << " " << (proposalAction == "accept" ? "aceita" : "rejeitada") << ".\n";
                if (!promotedId.empty()) std::cout << "Destino: " << promotedId << "\n";
            } else {
                std::cerr << "Falha ao processar proposta: " << proposalError << "\n";
            }
            return ok ? 0 : kExitConfig;
        }

        if (command == "prune") {
            if (days < 0) days = 180;
            if (days > 3650) days = 3650;
            auto pruned = memory.prune(projectId, days);
            if (opt.json) {
                std::cout << json{{"command", "prune"}, {"database", dbPath.string()}, {"projectId", projectId},
                                  {"days", days}, {"episodes", pruned.episodes}, {"hits", pruned.hits},
                                  {"usage", pruned.usage}}.dump(2) << "\n";
            } else {
                std::cout << "Retencao aplicada (" << days << " dias): "
                          << pruned.episodes << " episodio(s), " << pruned.hits << " hit(s), "
                          << pruned.usage << " usage removidos.\n";
            }
        } else {
            const bool ok = memory.purgeProject(projectId, keepAudit, true, dropTombstones);
            if (opt.json) {
                std::cout << json{{"command", "purge"}, {"database", dbPath.string()}, {"projectId", projectId},
                                  {"ok", ok}, {"keepAudit", keepAudit}}.dump(2) << "\n";
            } else {
                std::cout << (ok ? "Expurgo concluido" : "Expurgo incompleto")
                          << " | auditoria: " << (keepAudit ? "preservada" : "removida")
                          << "\n";
            }
            return ok ? 0 : kExitConfig;
        }
        return 0;
    }

    std::error_code ec;
    if (!fs::is_regular_file(dbPath, ec)) {
        std::cerr << "Banco de memoria nao encontrado: " << dbPath.string() << "\n";
        return kExitConfig;
    }

    // A telemetria vive em banco proprio desde a 2.5.0. O relatorio le o
    // conhecimento em dbPath e anexa a telemetria quando o layout padrao existe.
    fs::path telemetryPath = dbPath;
    if (dbPath.filename() == "memory.db" && dbPath.parent_path().filename() == "memory" &&
        dbPath.parent_path().parent_path().filename() == ".arestrix") {
        telemetryPath = dbPath.parent_path().parent_path() / "telemetry" / "telemetry.db";
    }

    if (command == "report" && recurrence) {
        const fs::path recurrencePath = fs::is_regular_file(telemetryPath, ec) ? telemetryPath : dbPath;
        taskforge::memory::MemoryStore store(recurrencePath.string(), 0, true);
        std::string openError;
        if (!store.open(openError)) {
            std::cerr << "Falha ao abrir a telemetria: " << openError << "\n";
            return kExitConfig;
        }
        taskforge::Json out = store.recurrenceReport(
            "project:" + projectId, recurrenceSince, minVerdictRate, minCitationRate,
            minExecutions, minDistinctInputs, minReuseRate);
        out["database"] = recurrencePath.string();
        out["projectId"] = projectId;
        if (opt.json) {
            std::cout << out.dump(2) << "\n";
        } else {
            std::cout << "Marco de recorrencia: " << out.value("decision", std::string())
                      << "\n";
            std::cout << "Motivo: " << out.value("decisionReason", std::string()) << "\n";
            for (const auto& task : out["taskTypes"]) {
                std::cout << "  " << task.value("taskType", std::string())
                          << ": execucoes " << task.value("executions", 0LL)
                          << " | veredito " << (100.0 * task.value("verdictRate", 0.0))
                          << "% (aprovacao " << (100.0 * task.value("approvalRate", 0.0))
                          << "%) | inputs " << task.value("distinctInputs", 0LL)
                          << " | citacao " << (100.0 * task.value("citationRate", 0.0))
                          << "% | reuso " << (100.0 * task.value("reuseRate", 0.0))
                          << "% | tokens/exec " << task.value("tokensPerExecution", 0.0)
                          << (task.value("ok", false) ? " | OK" : " | abaixo") << "\n";
            }
        }
        return 0;
    }

    if (command == "trace") {
        const fs::path tracePath = fs::is_regular_file(telemetryPath, ec) ? telemetryPath : dbPath;
        taskforge::memory::MemoryStore store(tracePath.string(), 0, true);
        std::string openError;
        if (!store.open(openError)) {
            std::cerr << "Falha ao abrir a telemetria: " << openError << "\n";
            return kExitConfig;
        }
        taskforge::Json out = store.getTrace("project:" + projectId, traceRun, traceNode);
        out["database"] = tracePath.string();
        out["projectId"] = projectId;
        if (out.contains("traceId")) {
            if (opt.json) {
                std::cout << out.dump(2) << "\n";
            } else {
                std::cout << "Trace " << out.value("traceId", std::string())
                          << " | run " << traceRun << " | no " << traceNode
                          << " | conhecimento v" << out.value("knowledgeVersion", 0LL) << "\n";
                std::cout << "Tipo: " << out.value("taskType", std::string())
                          << " | saida: " << out.value("outcome", std::string())
                          << " | modelo: " << out.value("model", std::string()) << "\n";
                std::cout << "Passos: " << out["steps"].size()
                          << " | entregues: " << out["delivered"].size()
                          << " | usados: " << out["used"].size()
                          << " | passos cortados: " << out.value("truncatedSteps", 0LL) << "\n";
                for (const auto& step : out["steps"]) {
                    std::cout << "  [" << step.value("kind", std::string()) << "] "
                              << "consulta " << step.value("queryHash", std::string()).substr(0, 16)
                              << " | candidatos " << step["candidates"].size()
                              << " | cortados " << step.value("truncatedCandidates", 0LL) << "\n";
                }
            }
            return 0;
        }
        std::cerr << "Trace nao encontrado para run " << traceRun << " e no " << traceNode << "\n";
        return kExitConfig;
    }

    sqlite3* db = nullptr;
    if (sqlite3_open_v2(dbPath.string().c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        std::cerr << "Falha ao abrir o banco: " << (db ? sqlite3_errmsg(db) : "sqlite") << "\n";
        if (db) sqlite3_close(db);
        return kExitConfig;
    }

    bool hasTelemetry = false;
    if (telemetryPath != dbPath && fs::is_regular_file(telemetryPath, ec)) {
        char* quoted = sqlite3_mprintf("%Q", telemetryPath.string().c_str());
        const std::string attachSql = "ATTACH DATABASE " + std::string(quoted ? quoted : "''") +
                                      " AS telemetry";
        sqlite3_free(quoted);
        hasTelemetry = sqlite3_exec(db, attachSql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK;
    }
    const std::string usageTable = hasTelemetry ? "telemetry.memory_usage" : "memory_usage";
    const std::string hitTable = hasTelemetry ? "telemetry.memory_hit" : "memory_hit";
    const std::string validationTable = hasTelemetry ? "telemetry.memory_validation" : "memory_validation";
    const std::string episodeTable = hasTelemetry ? "telemetry.memory_episode" : "memory_episode";

    auto prepare = [&](const char* sql, sqlite3_stmt** stmt) {
        return sqlite3_prepare_v2(db, sql, -1, stmt, nullptr) == SQLITE_OK;
    };

    json out{{"database", dbPath.string()}, {"runs", 0}, {"successRuns", 0}, {"failureRuns", 0},
             {"retries", 0}, {"promptTokens", 0}, {"completionTokens", 0}, {"totalTokens", 0},
             {"cachedTokens", 0}, {"cacheWriteTokens", 0},
             {"calls", 0}, {"avgLatencyMs", 0.0}, {"memoryContextChars", 0}, {"memoryEnabledRuns", 0},
             {"hits", json{{"total", 0}, {"injected", 0}, {"used", 0}, {"consulted", 0},
                           {"usedInjected", 0}, {"success", 0}, {"failure", 0}}},
             {"modes", json::array()}, {"nodes", json::array()}};

    sqlite3_stmt* st = nullptr;
    const std::string usageSql =
        "SELECT COUNT(*), COALESCE(SUM(CASE WHEN outcome='success' THEN 1 ELSE 0 END),0), "
        "COALESCE(SUM(CASE WHEN outcome='failure' THEN 1 ELSE 0 END),0), COALESCE(SUM(retries),0), "
        "COALESCE(SUM(prompt_tokens),0), COALESCE(SUM(completion_tokens),0), COALESCE(SUM(total_tokens),0), "
        "COALESCE(SUM(calls),0), COALESCE(AVG(latency_ms),0), COALESCE(SUM(memory_context_chars),0), "
        "COALESCE(SUM(memory_enabled),0) FROM " + usageTable;
    if (prepare(usageSql.c_str(), &st)) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            out["runs"] = sqlite3_column_int64(st, 0);
            out["successRuns"] = sqlite3_column_int64(st, 1);
            out["failureRuns"] = sqlite3_column_int64(st, 2);
            out["retries"] = sqlite3_column_int64(st, 3);
            out["promptTokens"] = sqlite3_column_int64(st, 4);
            out["completionTokens"] = sqlite3_column_int64(st, 5);
            out["totalTokens"] = sqlite3_column_int64(st, 6);
            out["calls"] = sqlite3_column_int64(st, 7);
            out["avgLatencyMs"] = sqlite3_column_double(st, 8);
            out["memoryContextChars"] = sqlite3_column_int64(st, 9);
            out["memoryEnabledRuns"] = sqlite3_column_int64(st, 10);
        }
        sqlite3_finalize(st);
        st = nullptr;
    }

    const std::string cachedSql =
        "SELECT COALESCE(SUM(cached_tokens),0), COALESCE(SUM(cache_write_tokens),0) FROM " + usageTable;
    if (prepare(cachedSql.c_str(), &st)) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            out["cachedTokens"] = sqlite3_column_int64(st, 0);
            out["cacheWriteTokens"] = sqlite3_column_int64(st, 1);
        }
        sqlite3_finalize(st);
        st = nullptr;
    }
    {
        const long long promptTokens = out.value("promptTokens", 0LL);
        const long long cachedTokens = out.value("cachedTokens", 0LL);
        out["cacheHitRate"] = promptTokens > 0
            ? static_cast<double>(cachedTokens) / static_cast<double>(promptTokens)
            : 0.0;
    }

    const std::string modesSql =
        "SELECT memory_enabled, COUNT(*), COALESCE(SUM(prompt_tokens),0), COALESCE(SUM(completion_tokens),0), "
        "COALESCE(SUM(total_tokens),0), COALESCE(SUM(calls),0), COALESCE(AVG(latency_ms),0), "
        "COALESCE(SUM(memory_context_chars),0), COALESCE(SUM(retries),0), "
        "COALESCE(SUM(CASE WHEN outcome='success' THEN 1 ELSE 0 END),0), "
        "COALESCE(SUM(CASE WHEN outcome='failure' THEN 1 ELSE 0 END),0) "
        "FROM " + usageTable + " GROUP BY memory_enabled ORDER BY memory_enabled DESC";
    if (prepare(modesSql.c_str(), &st)) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            out["modes"].push_back(json{{"memoryEnabled", sqlite3_column_int64(st, 0) != 0},
                                        {"runs", sqlite3_column_int64(st, 1)},
                                        {"promptTokens", sqlite3_column_int64(st, 2)},
                                        {"completionTokens", sqlite3_column_int64(st, 3)},
                                        {"totalTokens", sqlite3_column_int64(st, 4)},
                                        {"calls", sqlite3_column_int64(st, 5)},
                                        {"avgLatencyMs", sqlite3_column_double(st, 6)},
                                        {"memoryContextChars", sqlite3_column_int64(st, 7)},
                                        {"retries", sqlite3_column_int64(st, 8)},
                                        {"successRuns", sqlite3_column_int64(st, 9)},
                                        {"failureRuns", sqlite3_column_int64(st, 10)}});
        }
        sqlite3_finalize(st);
        st = nullptr;
    }

    const std::string nodesSql =
        "SELECT COALESCE(node_id,'(sem no)'), COUNT(*), COALESCE(SUM(prompt_tokens),0), "
        "COALESCE(SUM(completion_tokens),0), COALESCE(SUM(total_tokens),0), COALESCE(SUM(calls),0), "
        "COALESCE(AVG(latency_ms),0), COALESCE(SUM(memory_context_chars),0), COALESCE(SUM(retries),0), "
        "COALESCE(SUM(CASE WHEN outcome='success' THEN 1 ELSE 0 END),0), "
        "COALESCE(SUM(CASE WHEN outcome='failure' THEN 1 ELSE 0 END),0) "
        "FROM " + usageTable + " GROUP BY node_id ORDER BY SUM(total_tokens) DESC";
    if (prepare(nodesSql.c_str(), &st)) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            out["nodes"].push_back(json{{"nodeId", sqliteText(st, 0)},
                                        {"runs", sqlite3_column_int64(st, 1)},
                                        {"promptTokens", sqlite3_column_int64(st, 2)},
                                        {"completionTokens", sqlite3_column_int64(st, 3)},
                                        {"totalTokens", sqlite3_column_int64(st, 4)},
                                        {"calls", sqlite3_column_int64(st, 5)},
                                        {"avgLatencyMs", sqlite3_column_double(st, 6)},
                                        {"memoryContextChars", sqlite3_column_int64(st, 7)},
                                        {"retries", sqlite3_column_int64(st, 8)},
                                        {"successRuns", sqlite3_column_int64(st, 9)},
                                        {"failureRuns", sqlite3_column_int64(st, 10)}});
        }
        sqlite3_finalize(st);
        st = nullptr;
    }

    const std::string hitsSql =
        "SELECT COUNT(*), COALESCE(SUM(injected),0), COALESCE(SUM(consulted),0), "
        "COALESCE(SUM(used),0), "
        "COALESCE(SUM(CASE WHEN used=1 AND injected=1 THEN 1 ELSE 0 END),0), "
        "COALESCE(SUM(CASE WHEN used=1 AND consulted=1 AND injected=0 THEN 1 ELSE 0 END),0), "
        "COALESCE(SUM(CASE WHEN outcome='success' THEN 1 ELSE 0 END),0), "
        "COALESCE(SUM(CASE WHEN outcome='failure' THEN 1 ELSE 0 END),0) FROM " + hitTable;
    if (prepare(hitsSql.c_str(), &st)) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            out["hits"] = json{{"total", sqlite3_column_int64(st, 0)},
                               {"injected", sqlite3_column_int64(st, 1)},
                               {"consulted", sqlite3_column_int64(st, 2)},
                               {"used", sqlite3_column_int64(st, 3)},
                               {"citedFromBrief", sqlite3_column_int64(st, 4)},
                               {"citedFromSearch", sqlite3_column_int64(st, 5)},
                               {"usedInjected", sqlite3_column_int64(st, 4)},
                               {"success", sqlite3_column_int64(st, 6)},
                               {"failure", sqlite3_column_int64(st, 7)}};
        }
        sqlite3_finalize(st);
        st = nullptr;
    }

    out["invalidCitations"] = 0;
    const std::string invalidSql =
        "SELECT COALESCE(SUM(invalid_citations),0) FROM " + usageTable;
    if (prepare(invalidSql.c_str(), &st)) {
        if (sqlite3_step(st) == SQLITE_ROW) out["invalidCitations"] = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
        st = nullptr;
    }

    // Versao do esquema em cada banco (E2+). A telemetria e anexada quando existe.
    auto schemaVersionOf = [&](const std::string& prefix) -> std::string {
        sqlite3_stmt* versionStmt = nullptr;
        const std::string sql = "SELECT value FROM " + prefix + "memory_meta WHERE key='schema_version'";
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &versionStmt, nullptr) != SQLITE_OK) return "";
        std::string value;
        if (sqlite3_step(versionStmt) == SQLITE_ROW) value = sqliteText(versionStmt, 0);
        sqlite3_finalize(versionStmt);
        return value;
    };
    out["schemaVersion"] = json{{"knowledge", schemaVersionOf("")},
                                {"telemetry", schemaVersionOf(hasTelemetry ? "telemetry." : "")}};

    if (prepare("SELECT COUNT(*), COUNT(DISTINCT model), COALESCE(SUM(dim),0) FROM memory_embedding", &st)) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            out["embeddings"] = json{{"vectors", sqlite3_column_int64(st, 0)},
                                     {"models", sqlite3_column_int64(st, 1)},
                                     {"dimensions", sqlite3_column_int64(st, 2)}};
        }
        sqlite3_finalize(st);
        st = nullptr;
    }

    // E1: vereditos independentes por execucao e task_type.
    out["telemetryDatabase"] = hasTelemetry ? telemetryPath.string() : dbPath.string();
    out["validations"] = json{{"total", 0}, {"approved", 0}, {"rejected", 0}, {"episodes", 0}};
    const std::string validationSql =
        "SELECT COUNT(*), COALESCE(SUM(ok),0), COALESCE(SUM(CASE WHEN ok=0 THEN 1 ELSE 0 END),0), "
        "COUNT(DISTINCT episode_id) FROM " + validationTable;
    if (prepare(validationSql.c_str(), &st)) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            out["validations"] = json{{"total", sqlite3_column_int64(st, 0)},
                                      {"approved", sqlite3_column_int64(st, 1)},
                                      {"rejected", sqlite3_column_int64(st, 2)},
                                      {"episodes", sqlite3_column_int64(st, 3)}};
        }
        sqlite3_finalize(st);
        st = nullptr;
    }

    out["taskTypes"] = json::array();
    const std::string taskTypeSql =
        "SELECT e.task_type, COUNT(*), "
        "COALESCE(SUM(CASE WHEN v.episode_id IS NULL THEN 0 ELSE 1 END),0), "
        "COALESCE(SUM(CASE WHEN v.episode_id IS NULL THEN 1 ELSE 0 END),0), "
        "COALESCE(SUM(CASE WHEN v.ok=1 THEN 1 ELSE 0 END),0), "
        "COALESCE(SUM(CASE WHEN v.ok=0 THEN 1 ELSE 0 END),0) "
        "FROM " + episodeTable + " e LEFT JOIN (SELECT episode_id, MAX(ok) AS ok FROM " +
        validationTable + " GROUP BY episode_id) v ON v.episode_id=e.id "
        "WHERE COALESCE(e.task_type,'')<>'' GROUP BY e.task_type ORDER BY COUNT(*) DESC";
    if (prepare(taskTypeSql.c_str(), &st)) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const long long episodes = sqlite3_column_int64(st, 1);
            const long long validated = sqlite3_column_int64(st, 2);
            out["taskTypes"].push_back(json{
                {"taskType", sqliteText(st, 0)},
                {"episodes", episodes},
                {"validated", validated},
                {"unvalidated", sqlite3_column_int64(st, 3)},
                {"approved", sqlite3_column_int64(st, 4)},
                {"rejected", sqlite3_column_int64(st, 5)},
                {"approvalRate", validated > 0
                     ? static_cast<double>(sqlite3_column_int64(st, 4)) / static_cast<double>(validated)
                     : 0.0}});
        }
        sqlite3_finalize(st);
        st = nullptr;
    }

    // E4: evidencia autocontida no banco de conhecimento.
    out["evidence"] = json{{"snapshots", 0}, {"targets", 0}, {"missingTargets", 0},
                           {"byKind", json::object()}, {"missingByKind", json::object()}};
    {
        long long snapshots = 0;
        long long targets = 0;
        if (prepare("SELECT COUNT(*), COUNT(DISTINCT target_kind || ':' || target_id) "
                    "FROM memory_evidence", &st)) {
            if (sqlite3_step(st) == SQLITE_ROW) {
                snapshots = sqlite3_column_int64(st, 0);
                targets = sqlite3_column_int64(st, 1);
            }
            sqlite3_finalize(st);
            st = nullptr;
        }
        json byKind = json::object();
        if (prepare("SELECT target_kind, COUNT(*) FROM memory_evidence "
                    "GROUP BY target_kind ORDER BY target_kind", &st)) {
            while (sqlite3_step(st) == SQLITE_ROW) {
                byKind[sqliteText(st, 0)] = sqlite3_column_int64(st, 1);
            }
            sqlite3_finalize(st);
            st = nullptr;
        }
        auto scalarCount = [&](const char* sql) -> long long {
            sqlite3_stmt* local = nullptr;
            long long value = 0;
            if (sqlite3_prepare_v2(db, sql, -1, &local, nullptr) == SQLITE_OK &&
                sqlite3_step(local) == SQLITE_ROW) {
                value = sqlite3_column_int64(local, 0);
            }
            if (local) sqlite3_finalize(local);
            return value;
        };
        const long long activeLessons = scalarCount(
            "SELECT COUNT(*) FROM memory_edge WHERE status='active' AND relation='HAS_LESSON'");
        const long long activeFacts = scalarCount(
            "SELECT COUNT(*) FROM memory_edge WHERE status='active' AND relation NOT IN "
            "('HAS_LESSON','CONTRADICTS','SUPERSEDES','GENERALIZES')");
        const long long activePlaybooks = scalarCount(
            "SELECT COUNT(*) FROM memory_playbook WHERE status='active'");
        auto kindCount = [&](const char* kind) -> long long {
            const std::string key(kind);
            return byKind.contains(key) && byKind[key].is_number()
                ? byKind[key].get<long long>() : 0LL;
        };
        json missing = json::object();
        long long missingTotal = 0;
        auto addMissing = [&](const char* kind, long long active) {
            const long long absent = std::max<long long>(0, active - kindCount(kind));
            missing[kind] = absent;
            missingTotal += absent;
        };
        addMissing("lesson", activeLessons);
        addMissing("fact", activeFacts);
        addMissing("playbook", activePlaybooks);
        out["evidence"] = json{{"snapshots", snapshots}, {"targets", targets},
                               {"missingTargets", missingTotal},
                               {"byKind", byKind}, {"missingByKind", missing}};
    }

    sqlite3_close(db);

    if (opt.json) {
        std::cout << out.dump(2) << "\n";
    } else {
        std::cout << "Banco: " << out["database"].str() << "\n";
        if (out.contains("telemetryDatabase") &&
            out["telemetryDatabase"].str() != out["database"].str()) {
            std::cout << "Telemetria: " << out["telemetryDatabase"].str() << "\n";
        }
        std::cout << "Execucoes: " << out["runs"].get<long long>()
                  << " | sucesso: " << out["successRuns"].get<long long>()
                  << " | falha: " << out["failureRuns"].get<long long>()
                  << " | chamadas: " << out["calls"].get<long long>()
                  << " | retries: " << out["retries"].get<long long>() << "\n";
        std::cout << "Tokens: " << out["totalTokens"].get<long long>()
                  << " (prompt " << out["promptTokens"].get<long long>()
                  << " / saida " << out["completionTokens"].get<long long>()
                  << " / cache " << out["cachedTokens"].get<long long>()
                  << " + " << out["cacheWriteTokens"].get<long long>() << " escrita)\n";
        std::cout << "Cache de prompt: " << out["cachedTokens"].get<long long>()
                  << " / " << out["promptTokens"].get<long long>() << " tokens de entrada ("
                  << (out["cacheHitRate"].get<double>() * 100.0) << "%)\n";
        std::cout << "Contexto: " << out["memoryContextChars"].get<long long>()
                  << " caracteres | runs com memoria: " << out["memoryEnabledRuns"].get<long long>() << "\n";
        std::cout << "Memorias injetadas: " << out["hits"]["injected"].get<long long>()
                  << " | citadas do brief: " << out["hits"]["citedFromBrief"].get<long long>()
                  << " | consultadas via busca: " << out["hits"]["consulted"].get<long long>()
                  << " | citadas da busca: " << out["hits"]["citedFromSearch"].get<long long>()
                  << " | citacoes invalidas: " << out["invalidCitations"].get<long long>() << "\n";
        std::cout << "Esquema: conhecimento " << out["schemaVersion"]["knowledge"].str()
                  << " | telemetria " << out["schemaVersion"]["telemetry"].str() << "\n";
        if (out.contains("evidence")) {
            std::cout << "Evidencias: " << out["evidence"]["snapshots"].get<long long>()
                      << " instantaneo(s) | alvos " << out["evidence"]["targets"].get<long long>()
                      << " | sem evidencia " << out["evidence"]["missingTargets"].get<long long>()
                      << "\n";
        }
        std::cout << "Validacoes: " << out["validations"]["total"].get<long long>()
                  << " veredito(s) em " << out["validations"]["episodes"].get<long long>()
                  << " execucao(oes) | aprovadas " << out["validations"]["approved"].get<long long>()
                  << " | reprovadas " << out["validations"]["rejected"].get<long long>() << "\n";
        for (const auto& taskType : out["taskTypes"]) {
            std::cout << "  " << taskType.value("taskType", std::string())
                      << ": execucoes=" << taskType["episodes"].get<long long>()
                      << " validadas=" << taskType["validated"].get<long long>()
                      << " sem_veredito=" << taskType["unvalidated"].get<long long>()
                      << " aprovacao=" << (taskType["approvalRate"].get<double>() * 100.0) << "%\n";
        }
        if (out.contains("embeddings")) {
            std::cout << "Embeddings: " << out["embeddings"]["vectors"].get<long long>()
                      << " vetores | " << out["embeddings"]["models"].get<long long>() << " modelo(s)\n";
        }
        for (const auto& mode : out["modes"]) {
            std::cout << "  " << (mode.value("memoryEnabled", false) ? "memoria ON " : "memoria OFF")
                      << ": runs=" << mode["runs"].get<long long>()
                      << " tokens=" << mode["totalTokens"].get<long long>() << "\n";
        }
    }
    return 0;
}

int runMcp(const std::vector<std::string>& args) {
    if (args.size() < 2 || args[1] == "--help" || args[1] == "-h") {
        std::cout << "arestrix-cli mcp list|test|tools [id] [--project <pasta>] [--json]\n";
        return args.size() < 2 ? kExitUsage : 0;
    }
    const std::string cmd = args[1];
    Options opt;
    std::vector<std::string> positional;
    std::string parseError;
    for (size_t i = 2; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--json") opt.json = true;
        else if (a == "--project") {
            if (i + 1 >= args.size()) { parseError = "faltou --project"; break; }
            opt.project = args[++i];
        } else if (a == "--root") {
            if (i + 1 >= args.size()) { parseError = "faltou --root"; break; }
            opt.root = args[++i];
        } else if (a == "--help" || a == "-h") {
            std::cout << "arestrix-cli mcp list|test|tools [id] [--project <pasta>] [--json]\n";
            return 0;
        } else if (a.rfind("--", 0) == 0) {
            parseError = "opcao desconhecida: " + a;
        } else {
            positional.push_back(a);
        }
    }
    if (!parseError.empty()) {
        std::cerr << "arestrix-cli mcp: " << parseError << "\n";
        return kExitUsage;
    }

    fs::path root = opt.root.empty() ? fs::current_path() : fs::absolute(opt.root);
    if (!opt.project.empty()) {
        ProjectPaths project = resolveProject(opt.project);
        if (!project.ok) {
            if (opt.json) std::cout << json{{"ok", false}, {"error", project.error}}.dump() << "\n";
            else std::cerr << "arestrix-cli mcp: " << project.error << "\n";
            return kExitConfig;
        }
        root = project.root;
    }

    if (cmd == "list") {
        json servers = rt::McpToolbox::listProjectServers(root);
        if (opt.json) {
            std::cout << json{{"ok", true}, {"root", root.string()}, {"servers", servers}}.dump(2) << "\n";
        } else {
            for (const auto& server : servers) {
                std::cout << server.value("id", std::string()) << "  "
                          << server.value("name", std::string()) << "  "
                          << server.value("transport", std::string()) << "\n";
            }
        }
        return 0;
    }

    if (cmd != "test" && cmd != "tools") {
        std::cerr << "arestrix-cli mcp: comando desconhecido: " << cmd << "\n";
        return kExitUsage;
    }
    if (positional.empty()) {
        std::cerr << "arestrix-cli mcp " << cmd << ": informe o id do servidor\n";
        return kExitUsage;
    }
    const std::string serverId = positional[0];
    json tools = json::array();
    std::string error;
    std::string errorCode;
    std::string errorDetail;

    if (native::isNativeServer(serverId)) {
        const auto* ns = native::findServer(serverId);
        if (!ns) {
            error = "servidor nativo nao encontrado: " + serverId;
            errorCode = "server_not_found";
        } else {
            for (const auto& tool : ns->tools) {
                tools.push_back(json{{"name", tool.name}, {"description", tool.description},
                                     {"inputSchema", tool.inputSchema}, {"risk", tool.risk}});
            }
        }
    } else {
        try {
            auto cfg = rt::McpToolbox::loadServerConfig(root, serverId);
            mcp::McpClient client;
            mcp::McpErrorInfo info;
            const auto found = client.listTools(cfg, 20000, &info);
            for (const auto& tool : found) {
                tools.push_back(json{{"name", tool.name}, {"description", tool.description},
                                     {"inputSchema", tool.inputSchema}});
            }
            if (found.empty() && !info.empty()) {
                error = info.message;
                errorCode = info.codeName();
                errorDetail = info.detail;
            }
        } catch (const std::exception& ex) {
            error = ex.what();
        }
    }

    const bool ok = error.empty();
    if (opt.json) {
        json out{{"ok", ok}, {"server", serverId}, {"root", root.string()}, {"tools", tools}};
        if (!error.empty()) out["error"] = error;
        if (!errorCode.empty()) out["errorCode"] = errorCode;
        if (!errorDetail.empty()) out["errorDetail"] = errorDetail;
        std::cout << out.dump(2) << "\n";
    } else if (ok) {
        for (const auto& tool : tools) {
            std::cout << tool.value("name", std::string());
            const std::string desc = tool.value("description", std::string());
            if (!desc.empty()) std::cout << "  " << desc;
            std::cout << "\n";
        }
    } else {
        std::cerr << "mcp " << serverId << ": " << error << "\n";
    }
    return ok ? 0 : kExitRuntime;
}

int runProject(const std::vector<std::string>& args) {
    if (args.size() < 2 || args[1] == "--help" || args[1] == "-h") {
        std::cout << "arestrix-cli project info|validate|graphs [--project <pasta>] [--root <pasta>] [--json]\n";
        return args.size() < 2 ? kExitUsage : 0;
    }
    const std::string cmd = args[1];
    Options opt;
    std::string parseError;
    for (size_t i = 2; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--json") opt.json = true;
        else if (a == "--project") {
            if (i + 1 >= args.size()) { parseError = "faltou --project"; break; }
            opt.project = args[++i];
        } else if (a == "--root") {
            if (i + 1 >= args.size()) { parseError = "faltou --root"; break; }
            opt.root = args[++i];
        } else {
            parseError = "opcao desconhecida: " + a;
        }
    }
    if (!parseError.empty()) {
        std::cerr << "arestrix-cli project: " << parseError << "\n";
        return kExitUsage;
    }

    fs::path root = opt.root.empty() ? fs::current_path() : fs::absolute(opt.root);
    if (!opt.project.empty()) {
        std::error_code ec;
        root = fs::absolute(opt.project, ec);
        if (root.filename() == "arestrix.project.json") root = root.parent_path();
    }
    json manifest;
    std::string error;
    if (!readJsonFile(root / "arestrix.project.json", manifest, error)) {
        if (opt.json) std::cout << json{{"ok", false}, {"error", "manifesto: " + error}}.dump() << "\n";
        else std::cerr << "arestrix-cli project: manifesto: " << error << "\n";
        return kExitConfig;
    }

    json pipelines = json::array();
    if (manifest.contains("pipelines") && manifest["pipelines"].is_array()) pipelines = manifest["pipelines"];

    if (cmd == "info") {
        json out{{"ok", true}, {"root", root.string()},
                 {"projectId", manifest.value("projectId", std::string())},
                 {"name", manifest.value("name", std::string())},
                 {"version", manifest.value("version", std::string())},
                 {"rootPath", manifest.value("rootPath", std::string())},
                 {"pipelines", pipelines}};
        if (opt.json) std::cout << out.dump(2) << "\n";
        else {
            std::cout << "Projeto: " << out["name"].str() << " (" << out["projectId"].str() << ")\n";
            std::cout << "Versao: " << out["version"].str() << "\n";
            std::cout << "Raiz: " << root.string() << "\n";
            for (const auto& p : pipelines) {
                std::cout << "  pipeline: " << p.value("id", std::string()) << " -> "
                          << p.value("file", std::string());
                if (p.value("isPrimary", false)) std::cout << " (primario)";
                std::cout << "\n";
            }
        }
        return 0;
    }

    if (cmd == "graphs") {
        if (opt.json) std::cout << json{{"ok", true}, {"root", root.string()}, {"pipelines", pipelines}}.dump(2) << "\n";
        else for (const auto& p : pipelines) std::cout << p.value("id", std::string()) << " " << p.value("file", std::string()) << "\n";
        return 0;
    }

    if (cmd != "validate") {
        std::cerr << "arestrix-cli project: comando desconhecido: " << cmd << "\n";
        return kExitUsage;
    }

    json checks = json::array();
    bool ok = true;
    for (const auto& p : pipelines) {
        const std::string file = p.value("file", std::string());
        if (file.empty()) continue;
        const fs::path graphFile = root / file;
        core::Graph graph;
        std::string graphError;
        bool good = loadGraph(graphFile, graph, graphError);
        if (good) {
            try {
                good = !compiler::TaskflowGenerator::generateSource(graph).empty();
                if (!good) graphError = "codegen vazio";
            } catch (const std::exception& ex) {
                good = false;
                graphError = ex.what();
            }
        }
        checks.push_back(json{{"file", file}, {"ok", good}, {"error", graphError}});
        ok = ok && good;
    }
    if (opt.json) std::cout << json{{"ok", ok}, {"root", root.string()}, {"checks", checks}}.dump(2) << "\n";
    else {
        for (const auto& c : checks) {
            std::cout << (c.value("ok", false) ? "OK   " : "FALHA ") << c.value("file", std::string());
            if (!c.value("error", std::string()).empty()) std::cout << "  " << c.value("error", std::string());
            std::cout << "\n";
        }
        std::cout << (ok ? "project validate: OK\n" : "project validate: FALHOU\n");
    }
    return ok ? 0 : kExitPreflight;
}

int runCheck(const std::vector<std::string>& args) {
    Options opt;
    std::string parseError;
    if (!parseOptions(args, 1, opt, parseError)) {
        std::cerr << "arestrix-cli check: " << parseError << "\n";
        return kExitUsage;
    }
    if (opt.help) {
        std::cout << "arestrix-cli check [--project <pasta> | <grafo.json>] [--require-env NOME] [--json] [--ci]\n";
        return 0;
    }
    if (opt.ci) opt.json = true;

    fs::path root = opt.root.empty() ? fs::current_path() : fs::absolute(opt.root);
    fs::path graphFile = opt.graph;
    if (!opt.project.empty()) {
        ProjectPaths project = resolveProject(opt.project);
        if (!project.ok) {
            if (opt.json) std::cout << json{{"ok", false}, {"error", project.error}}.dump() << "\n";
            else std::cerr << "arestrix-cli check: " << project.error << "\n";
            return kExitConfig;
        }
        root = project.root;
        if (graphFile.empty()) graphFile = project.graph;
    }
    if (graphFile.empty()) {
        std::cerr << "arestrix-cli check: informe um grafo ou --project\n";
        return kExitUsage;
    }

    json checks = json::array();
    auto add = [&](const std::string& name, bool ok, const std::string& detail) {
        checks.push_back(json{{"name", name}, {"ok", ok}, {"detail", detail}});
    };

    core::Graph graph;
    std::string graphError;
    bool graphOk = loadGraph(graphFile, graph, graphError);
    add("graph", graphOk, graphOk ? graphFile.string() : graphError);
    if (graphOk) {
        try {
            const std::string src = compiler::TaskflowGenerator::generateSource(graph);
            add("codegen", !src.empty(), std::to_string(src.size()) + " bytes");
        } catch (const std::exception& ex) {
            add("codegen", false, ex.what());
        }
    }

    std::error_code ec;
    add("root", fs::is_directory(root, ec), root.string());

    const auto runtime = build::locateRuntime();
    add("runtime", runtime.ok, runtime.ok ? runtime.home.string() : runtime.error);

    const auto toolchain = build::detectToolchain();
    add("toolchain", toolchain.kind != build::Toolchain::Kind::None, toolchain.description);

    for (const auto& name : opt.requireEnv) {
        if (!validEnvName(name)) {
            add("env:" + name, false, "nome invalido");
            continue;
        }
        const bool present = !persistedOrProcessEnv(name).empty();
        add("env:" + name, present, present ? "presente" : "ausente");
    }

    bool ok = true;
    for (const auto& check : checks) if (!check.value("ok", false)) ok = false;
    if (opt.json) {
        json out{{"ok", ok}, {"graph", graphFile.string()}, {"root", root.string()}, {"checks", checks}};
        std::cout << out.dump() << "\n";
    } else {
        for (const auto& check : checks) {
            std::cout << (check.value("ok", false) ? "OK   " : "FALHA ") << check.value("name", std::string())
                      << "  " << check.value("detail", std::string()) << "\n";
        }
        std::cout << (ok ? "check: OK\n" : "check: FALHOU\n");
    }
    return ok ? 0 : kExitPreflight;
}

struct BuildOutcome {
    build::BuildResult result;
    bool timeoutHit = false;
    int exitCode = kExitRuntime;
    std::string error;
};

bool stdinIsTerminal() {
#ifdef _WIN32
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    if (input == nullptr || input == INVALID_HANDLE_VALUE) return false;
    DWORD mode = 0;
    if (GetConsoleMode(input, &mode) != 0) return true;
    // Git Bash/mintty usa um pty em pipe; o NUL (DEVNULL) e FILE_TYPE_CHAR.
    return _isatty(_fileno(stdin)) != 0 && GetFileType(input) == FILE_TYPE_PIPE;
#else
    return isatty(STDIN_FILENO) != 0;
#endif
}

std::string lowerText(std::string value) {
    for (char& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

std::string trimText(const std::string& value) {
    const size_t first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    const size_t last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::vector<std::string> splitList(const std::string& value) {
    std::vector<std::string> parts;
    std::stringstream ss(value);
    std::string part;
    while (std::getline(ss, part, ',')) {
        part = trimText(part);
        if (!part.empty()) parts.push_back(part);
    }
    return parts;
}

std::string optionValue(const json& option) {
    if (option.is_object()) {
        return option.value("value", option.value("label", std::string()));
    }
    if (option.is_string()) return option.str();
    return "";
}

std::string optionLabel(const json& option) {
    if (option.is_object()) {
        return option.value("label", option.value("value", std::string()));
    }
    if (option.is_string()) return option.str();
    return optionValue(option);
}

// Host interativo do CLI: le o pedido do runtime e pergunta no terminal. Nunca
// e usado quando --answers esta definido (CI/automacao) nem quando stdin nao e TTY.
std::string cliPromptInteraction(const std::string& requestJson, const std::atomic<bool>* cancel) {
    auto request = jsonutil::tryParse(requestJson);
    if (!request || !request->is_object()) {
        return json{{"error", "Pedido de interacao invalido."}}.dump();
    }
    const std::string requestId = request->value("requestId", std::string());
    const auto cancelledResult = [&]() {
        return json{{"requestId", requestId}, {"cancelled", true}}.dump();
    };
    if (cancel && cancel->load()) return cancelledResult();

    const json form = request->contains("form") && (*request)["form"].is_object()
                          ? (*request)["form"] : json::object();
    const json fields = form.contains("fields") && form["fields"].is_array()
                            ? form["fields"] : json::array();
    const std::string title = form.value("title", request->value("label", std::string("Pergunta")));
    const std::string description = form.value("description", std::string());

    std::cout << "\n[INTERACAO] " << title << "\n";
    if (!description.empty()) std::cout << description << "\n";
    if (form.contains("context") && form["context"].is_object()) {
        const std::string context = form["context"].value("markdown", std::string());
        if (!context.empty()) std::cout << "\n" << context << "\n";
    }
    const std::string inputContext = request->value("inputContext", std::string());
    if (!inputContext.empty()) std::cout << "\nContexto do chamador:\n" << inputContext << "\n";
    if (request->value("sensitive", false)) {
        std::cout << "[aviso] resposta sensivel: o terminal ecoa o que for digitado.\n";
    }
    std::cout << "Digite :q para cancelar a interacao.\n";

    const auto readLine = [&](std::string& line) -> bool {
        if (!std::getline(std::cin, line)) return false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    };

    json answers = json::object();
    for (const auto& field : fields) {
        if (!field.is_object()) continue;
        const std::string id = field.value("id", std::string());
        if (id.empty()) continue;
        const std::string type = field.value("type", std::string("text"));
        const std::string label = field.value("label", id);
        const bool required = field.value("required", false);
        const json options = field.contains("options") && field["options"].is_array()
                                 ? field["options"] : json::array();
        const bool hasDefault = field.contains("defaultValue") && !field["defaultValue"].is_null();

        while (true) {
            if (cancel && cancel->load()) return cancelledResult();
            std::cout << "\n" << label;
            if (required) std::cout << " *";
            std::cout << " [" << type << "]\n";
            if (!options.empty()) {
                for (size_t i = 0; i < options.size(); ++i) {
                    std::cout << "  " << (i + 1) << ") " << optionLabel(options[i]) << "\n";
                }
            }
            if (hasDefault) std::cout << "  padrao: " << field["defaultValue"].dump() << "\n";
            std::cout << "> " << std::flush;

            std::string line;
            if (!readLine(line)) return cancelledResult();
            if (trimText(line) == ":q" || lowerText(trimText(line)) == "cancel" ||
                lowerText(trimText(line)) == "cancelar") {
                return cancelledResult();
            }

            if (trimText(line).empty()) {
                if (hasDefault) {
                    answers[id] = field["defaultValue"];
                    break;
                }
                if (required) {
                    std::cout << "Campo obrigatorio.\n";
                    continue;
                }
                break;
            }

            if (type == "number") {
                try {
                    size_t used = 0;
                    const double number = std::stod(line, &used);
                    if (used != line.size() || !std::isfinite(number)) throw std::invalid_argument("invalid");
                    answers[id] = number;
                    break;
                } catch (...) {
                    std::cout << "Informe um numero valido.\n";
                    continue;
                }
            }

            if (type == "boolean") {
                const std::string value = lowerText(trimText(line));
                if (value == "s" || value == "sim" || value == "y" || value == "yes" ||
                    value == "1" || value == "true") {
                    answers[id] = true;
                    break;
                }
                if (value == "n" || value == "nao" || value == "não" || value == "no" ||
                    value == "0" || value == "false") {
                    answers[id] = false;
                    break;
                }
                std::cout << "Responda s ou n.\n";
                continue;
            }

            if (type == "choice") {
                std::string selected = trimText(line);
                if (!options.empty()) {
                    bool matched = false;
                    const std::string maybeIndex = trimText(line);
                    if (!maybeIndex.empty() &&
                        std::all_of(maybeIndex.begin(), maybeIndex.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; })) {
                        int index = 0;
                        if (parsePositiveInt(maybeIndex, index) && index >= 1 &&
                            static_cast<size_t>(index) <= options.size()) {
                            selected = optionValue(options[static_cast<size_t>(index - 1)]);
                            matched = true;
                        }
                    }
                    if (!matched) {
                        for (const auto& option : options) {
                            if (selected == optionValue(option) || selected == optionLabel(option)) {
                                selected = optionValue(option);
                                matched = true;
                                break;
                            }
                        }
                    }
                    if (!matched) {
                        std::cout << "Escolha uma das opcoes listadas.\n";
                        continue;
                    }
                }
                answers[id] = selected;
                break;
            }

            if (type == "multi_choice") {
                const auto parts = splitList(line);
                json selected = json::array();
                bool valid = true;
                for (const auto& part : parts) {
                    std::string value = part;
                    bool matched = false;
                    if (!options.empty()) {
                        if (std::all_of(part.begin(), part.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; })) {
                            int index = 0;
                            if (parsePositiveInt(part, index) && index >= 1 &&
                                static_cast<size_t>(index) <= options.size()) {
                                value = optionValue(options[static_cast<size_t>(index - 1)]);
                                matched = true;
                            }
                        }
                        if (!matched) {
                            for (const auto& option : options) {
                                if (part == optionValue(option) || part == optionLabel(option)) {
                                    value = optionValue(option);
                                    matched = true;
                                    break;
                                }
                            }
                        }
                    } else {
                        matched = true;
                    }
                    if (!matched) {
                        valid = false;
                        break;
                    }
                    selected.push_back(value);
                }
                if (!valid) {
                    std::cout << "Use numeros ou valores separados por virgula.\n";
                    continue;
                }
                if (required && selected.empty()) {
                    std::cout << "Escolha ao menos uma opcao.\n";
                    continue;
                }
                answers[id] = selected;
                break;
            }

            // text, textarea, date e tipos desconhecidos: texto cru.
            answers[id] = line;
            break;
        }
    }

    return json{{"requestId", requestId}, {"answers", answers}}.dump();
}

BuildOutcome executeBuild(const core::Graph& graph, const fs::path& root, const Options& opt,
                          const build::BuildEvents& ev) {
    std::atomic<bool> cancel{false};
    std::atomic<bool> done{false};
    std::atomic<bool> timeoutHit{false};
    build::BuildResult result;
    build::BuildEvents events = ev;
    const bool useCliPrompt = opt.answersFile.empty() && !opt.json && !opt.ci && stdinIsTerminal();
    if (useCliPrompt && !events.onInteraction) events.onInteraction = cliPromptInteraction;
    const std::string oldHostKind = platform::getEnv("ARESTRIX_INTERACTION_HOST_KIND");
    platform::setProcessEnv("ARESTRIX_INTERACTION_HOST_KIND", useCliPrompt ? "cli" : "");
    std::thread worker([&]() {
        result = build::buildAndRun(graph, root, events, &cancel);
        done = true;
    });
    if (opt.timeoutSeconds > 0) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(opt.timeoutSeconds);
        while (!done.load() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!done.load()) {
            timeoutHit = true;
            cancel = true;
        }
    }
    worker.join();
    platform::setProcessEnv("ARESTRIX_INTERACTION_HOST_KIND", oldHostKind);

    BuildOutcome out;
    out.result = result;
    out.timeoutHit = timeoutHit;
    out.error = timeoutHit ? ("timeout de " + std::to_string(opt.timeoutSeconds) + "s") : result.error;
    out.exitCode = (result.success && !timeoutHit) ? 0
                 : (timeoutHit ? kExitTimeout : (result.stage == "toolchain" ? kExitDependency : kExitRuntime));
    return out;
}

// ---------------------------------------------------------------------------
// E9: executor do protocolo A/B pareado.
// ---------------------------------------------------------------------------
struct AbEnvScope {
    std::vector<std::pair<std::string, std::string>> saved;
    void set(const std::string& name, const std::string& value) {
        saved.push_back({name, platform::getEnv(name)});
        platform::setProcessEnv(name, value);
    }
    ~AbEnvScope() {
        for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
            platform::setProcessEnv(it->first, it->second);
        }
    }
};

long long abMaxRowid(const fs::path& dbPath, const std::string& table) {
    std::error_code ec;
    if (!fs::is_regular_file(dbPath, ec)) return 0;
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(dbPath.string().c_str(), &db,
                        SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return 0;
    }
    sqlite3_busy_timeout(db, 5000);
    sqlite3_stmt* st = nullptr;
    long long value = 0;
    const std::string sql = "SELECT COALESCE(MAX(rowid),0) FROM " + table;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW) {
        value = sqlite3_column_int64(st, 0);
    }
    if (st) sqlite3_finalize(st);
    sqlite3_close(db);
    return value;
}

struct AbTelemetryFacts {
    bool episodeFound = false;
    std::string episodeId;
    std::string runId;
    std::string outcome;
    std::string errorClass;
    bool validationFound = false;
    bool validationOk = false;
    long long tokens = 0;
    long long calls = 0;
    long long httpRetries = 0;
    long long latencyMs = 0;
    long long cachedTokens = 0;
};

AbTelemetryFacts abReadFacts(const fs::path& telemetryDb, const std::string& nodeId,
                             const std::string& itemId, long long episodeMark,
                             long long usageMark, long long validationMark) {
    AbTelemetryFacts facts;
    const std::string path = telemetryDb.string();

    sqlite3* db = nullptr;
    if (sqlite3_open_v2(path.c_str(), &db,
                        SQLITE_OPEN_READONLY | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return facts;
    }
    sqlite3_busy_timeout(db, 5000);

    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db,
            "SELECT id,run_id,COALESCE(outcome,''),COALESCE(error_class,'') "
            "FROM memory_episode WHERE rowid>? AND node_id=? AND item_id=? "
            "ORDER BY rowid DESC LIMIT 1", -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, episodeMark);
        sqlite3_bind_text(st, 2, nodeId.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, itemId.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(st) == SQLITE_ROW) {
            facts.episodeFound = true;
            const auto text = [&](int col) {
                const unsigned char* raw = sqlite3_column_text(st, col);
                return raw ? std::string(reinterpret_cast<const char*>(raw)) : std::string();
            };
            facts.episodeId = text(0);
            facts.runId = text(1);
            facts.outcome = text(2);
            facts.errorClass = text(3);
        }
    }
    if (st) sqlite3_finalize(st);
    st = nullptr;

    if (facts.episodeFound && !facts.runId.empty()) {
        if (sqlite3_prepare_v2(db,
                "SELECT ok,COALESCE(score,0) FROM memory_validation "
                "WHERE rowid>? AND run_id=? AND node_id=? ORDER BY rowid DESC LIMIT 1",
                -1, &st, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, validationMark);
            sqlite3_bind_text(st, 2, facts.runId.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 3, nodeId.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(st) == SQLITE_ROW) {
                facts.validationFound = true;
                facts.validationOk = sqlite3_column_int(st, 0) != 0;
            }
        }
        if (st) sqlite3_finalize(st);
        st = nullptr;

        if (sqlite3_prepare_v2(db,
                "SELECT COALESCE(SUM(total_tokens),0),COALESCE(SUM(calls),0),"
                "COALESCE(SUM(retries),0),COALESCE(SUM(latency_ms),0),"
                "COALESCE(SUM(cached_tokens),0) FROM memory_usage "
                "WHERE rowid>? AND run_id=? AND node_id=?", -1, &st, nullptr) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, usageMark);
            sqlite3_bind_text(st, 2, facts.runId.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 3, nodeId.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(st) == SQLITE_ROW) {
                facts.tokens = sqlite3_column_int64(st, 0);
                facts.calls = sqlite3_column_int64(st, 1);
                facts.httpRetries = sqlite3_column_int64(st, 2);
                facts.latencyMs = sqlite3_column_int64(st, 3);
                facts.cachedTokens = sqlite3_column_int64(st, 4);
            }
        }
        if (st) sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return facts;
}

std::string abExitErrorClass(int exitCode, bool timeout, const std::string& error) {
    if (timeout || exitCode == kExitTimeout) return "transport_timeout";
    if (exitCode == kExitDependency || exitCode == kExitConfig) return "sandbox_or_tool_unavailable";
    std::string lower = error;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower.find("429") != std::string::npos) return "provider_429";
    if (lower.find("timeout") != std::string::npos) return "transport_timeout";
    if (lower.find("provider") != std::string::npos ||
        lower.find("network") != std::string::npos ||
        lower.find("conexao") != std::string::npos) {
        return "provider_5xx";
    }
    if (lower.find("compil") != std::string::npos ||
        lower.find("toolchain") != std::string::npos) {
        return "sandbox_or_tool_unavailable";
    }
    return "agent_exception";
}

int runMemoryAbExecutor(const fs::path& suitePath, const fs::path& pipelinePath,
                        const std::string& nodeId, int repetitions, long long seed,
                        const fs::path& rootArg, const std::string& projectId,
                        const fs::path& dbPath, bool jsonOutput) {
    std::error_code ec;
    const fs::path root = fs::absolute(rootArg, ec);
    const fs::path pipeline = pipelinePath.is_absolute() ? pipelinePath : (root / pipelinePath);
    std::string error;
    taskforge::Json suite;
    if (!readJsonFile(suitePath, suite, error)) {
        std::cerr << "Falha ao ler --suite: " << error << "\n";
        return kExitConfig;
    }
    taskforge::Json order = taskforge::memory::MemoryAbProtocol::buildRunOrder(
        suite, repetitions, static_cast<uint32_t>(seed), error);
    if (!order.value("ok", false)) {
        std::cerr << "Conjunto A/B invalido: " << error << "\n";
        return kExitConfig;
    }

    core::Graph graph;
    if (!loadGraph(pipeline, graph, error)) {
        std::cerr << "Falha ao ler --pipeline: " << error << "\n";
        return kExitConfig;
    }
    if (graph.getNodes().find(nodeId) == graph.getNodes().end()) {
        std::cerr << "Vertice nao encontrado no grafo: " << nodeId << "\n";
        return kExitConfig;
    }

    fs::path memoryDb = dbPath;
    if (memoryDb.empty()) memoryDb = root / ".arestrix" / "memory" / "memory.db";
    if (memoryDb.is_relative()) memoryDb = root / memoryDb;
    if (!fs::is_regular_file(memoryDb, ec)) {
        std::cerr << "Banco de memoria nao encontrado: " << memoryDb.string() << "\n";
        return kExitConfig;
    }

    auto& memory = taskforge::memory::MemoryService::getInstance();
    memory.closeProject(projectId);
    if (!memory.configure(projectId, true, memoryDb.string())) {
        std::cerr << "Falha ao abrir o banco de memoria: " << memoryDb.string() << "\n";
        return kExitConfig;
    }

    const std::string stamp = std::to_string(
        std::chrono::system_clock::now().time_since_epoch().count());
    const fs::path abDir = root / ".arestrix" / "telemetry" / "ab";
    fs::create_directories(abDir, ec);
    const fs::path frozen = abDir / ("frozen-" + stamp + ".db");
    const fs::path measurement = abDir / ("measurement-" + stamp + ".db");
    const fs::path observationsPath = abDir / ("observations-" + stamp + ".json");
    const fs::path reportPath = abDir / ("report-" + stamp + ".json");

    std::string fingerprint;
    std::string freezeError;
    if (!memory.freezeKnowledge(projectId, frozen.string(), fingerprint, freezeError)) {
        std::cerr << "Falha ao congelar o conhecimento: " << freezeError << "\n";
        return kExitConfig;
    }

    taskforge::Json tasksById = taskforge::Json::object();
    for (const auto& task : suite["tasks"]) {
        tasksById[task.value("id", std::string())] = task;
    }

    taskforge::Json observations = taskforge::Json::array();
    const auto& runOrder = order["order"];
    const size_t total = runOrder.size();
    if (!jsonOutput) {
        std::cout << "A/B: " << total << " execucoes, conhecimento congelado "
                  << fingerprint.substr(0, 12) << "\n";
    }

    for (size_t index = 0; index < total; ++index) {
        const auto& entry = runOrder[index];
        const std::string taskId = entry.value("taskId", std::string());
        const std::string arm = entry.value("arm", std::string());
        const int repetition = static_cast<int>(entry.value("repetition", 0LL));
        const auto& task = tasksById[taskId];
        const std::string input = task.value("input", std::string());
        const std::string category = task.value("category", std::string());

        int infraRetries = 0;
        AbTelemetryFacts facts;
        BuildOutcome outcome;
        bool timeout = false;
        for (int attempt = 0; attempt <= 2; ++attempt) {
            const long long episodeMark = abMaxRowid(measurement, "memory_episode");
            const long long usageMark = abMaxRowid(measurement, "memory_usage");
            const long long validationMark = abMaxRowid(measurement, "memory_validation");

            {
                AbEnvScope env;
                env.set("ARESTRIX_PROJECT_ROOT", root.string());
                env.set("ARESTRIX_MEMORY_DB", frozen.string());
                env.set("ARESTRIX_TELEMETRY_DB", measurement.string());
                env.set("ARESTRIX_AB_ARM", arm);
                env.set("ARESTRIX_AB_REPETITION", std::to_string(repetition));
                env.set("ARESTRIX_AB_NODE", nodeId);
                env.set("ARESTRIX_AB_TASK_INPUT", input);
                env.set("ARESTRIX_ITEM_ID", taskId);
                env.set("ARESTRIX_MEMORY_READONLY", arm == "on" ? "1" : "");
                env.set("ARESTRIX_MEMORY_DISABLE", arm == "off" ? "1" : "");

                Options abOpt;
                abOpt.root = root;
                abOpt.quiet = true;
                abOpt.json = true;
                abOpt.timeoutSeconds = 900;
                build::BuildEvents events;
                events.onPhase = [](const std::string&, const std::string&) {};
                events.onLog = [](const std::string&, bool) {};
                events.onTelemetry = [](const std::string&) {};
                outcome = executeBuild(graph, root, abOpt, events);
                timeout = outcome.timeoutHit;
            }

            facts = abReadFacts(measurement, nodeId, taskId, episodeMark, usageMark, validationMark);
            std::string errorClass = facts.errorClass;
            bool retryable = false;
            if (!facts.episodeFound) {
                errorClass = abExitErrorClass(outcome.exitCode, timeout, outcome.error);
                retryable = taskforge::rt::isInfrastructureErrorClass(errorClass);
            } else if (facts.outcome == "failure") {
                if (errorClass.empty()) errorClass = "agent_exception";
                retryable = taskforge::rt::isInfrastructureErrorClass(errorClass);
            } else if (!facts.validationFound) {
                errorClass.clear();
            }
            if (!retryable || attempt >= 2) {
                if (retryable) ++infraRetries;
                break;
            }
            ++infraRetries;
            if (!jsonOutput) {
                std::cout << "  infra " << taskId << " " << arm << " rep " << repetition
                          << " (tentativa " << (attempt + 1) << "), repetindo\n";
            }
        }

        bool ok = false;
        bool invalid = false;
        std::string errorClass = facts.errorClass;
        if (facts.episodeFound) {
            if (facts.validationFound) {
                ok = facts.validationOk;
            } else if (facts.outcome == "success") {
                invalid = true;
            } else {
                if (errorClass.empty()) errorClass = "agent_exception";
            }
        } else {
            errorClass = abExitErrorClass(outcome.exitCode, timeout, outcome.error);
        }

        observations.push_back(taskforge::Json{
            {"taskId", taskId},
            {"category", category},
            {"arm", arm},
            {"repetition", repetition},
            {"ok", ok},
            {"invalid", invalid},
            {"errorClass", errorClass},
            {"tokens", facts.tokens},
            {"turns", facts.calls},
            {"cost", 0.0},
            {"latencyMs", facts.latencyMs},
            {"retries", facts.httpRetries},
            {"infraRetries", infraRetries},
            {"cachedTokens", facts.cachedTokens},
            {"runId", facts.runId},
            {"episodeId", facts.episodeId}});

        if (!jsonOutput && ((index + 1) % 10 == 0 || index + 1 == total)) {
            std::cout << "  " << (index + 1) << "/" << total << " execucoes\n";
        }
    }

    taskforge::Json observationsDoc{{"observations", observations},
                                    {"frozenFingerprint", fingerprint},
                                    {"frozenPath", frozen.string()},
                                    {"measurementDb", measurement.string()}};
    std::ofstream obsOut(observationsPath, std::ios::binary | std::ios::trunc);
    if (obsOut) obsOut << observationsDoc.dump(2) << "\n";

    taskforge::Json report = taskforge::memory::MemoryAbProtocol::analyze(
        suite, observationsDoc, repetitions, error);
    std::string afterHash = project::RunnerSecurity::sha256File(frozen, error);
    report["frozenFingerprint"] = fingerprint;
    report["frozenFingerprintAfter"] = afterHash;
    report["knowledgeUnchanged"] = !afterHash.empty() && afterHash == fingerprint;
    report["frozenPath"] = frozen.string();
    report["measurementDb"] = measurement.string();
    report["observationsPath"] = observationsPath.string();
    report["reportPath"] = reportPath.string();
    report["observations"] = static_cast<long long>(observations.size());

    std::ofstream reportOut(reportPath, std::ios::binary | std::ios::trunc);
    if (reportOut) reportOut << report.dump(2) << "\n";

    if (jsonOutput) {
        std::cout << report.dump(2) << "\n";
    } else if (report.value("ok", false)) {
        std::cout << "Aprovacao: ON " << report["primary"]["on"].get<double>()
                  << " / OFF " << report["primary"]["off"].get<double>()
                  << " | delta " << report["primary"]["delta"].get<double>()
                  << " IC95 [" << report["primary"]["ciLow"].get<double>()
                  << ", " << report["primary"]["ciHigh"].get<double>() << "]\n";
        std::cout << "Infra excluida: " << report["infraEvents"].get<long long>()
                  << " (retentativas " << report["infraRetries"].get<long long>() << ")"
                  << " | tarefas no par: " << report["primary"]["n"].get<long long>()
                  << " | invalidas: " << report["invalidTasks"].size() << "\n";
        std::cout << "Conhecimento congelado: " << fingerprint.substr(0, 16)
                  << " | inalterado: " << (report.value("knowledgeUnchanged", false) ? "sim" : "nao")
                  << "\n";
        std::cout << "Observacoes: " << observationsPath.string() << "\n";
        std::cout << "Relatorio: " << reportPath.string() << "\n";
    } else {
        std::cerr << "Falha no A/B: " << report.value("error", error) << "\n";
    }
    return report.value("ok", false) && report.value("knowledgeUnchanged", false)
        ? 0 : kExitRuntime;
}

int runBatch(const Options& opt) {
    json batch;
    std::string error;
    if (!readJsonFile(opt.batchFile, batch, error)) {
        std::cerr << "arestrix-cli run --batch: " << error << "\n";
        return kExitConfig;
    }
    if (!batch.is_object() || !batch.contains("items") || !batch["items"].is_array()) {
        std::cerr << "arestrix-cli run --batch: manifesto precisa de items[]\n";
        return kExitConfig;
    }

    fs::path root = opt.root.empty() ? fs::current_path() : fs::absolute(opt.root);
    if (opt.root.empty() && batch.contains("root") && batch["root"].is_string()) {
        root = fs::absolute(batch["root"].get<std::string>());
    }
    fs::path graphFile = opt.graph;
    if (graphFile.empty() && batch.contains("graph") && batch["graph"].is_string()) {
        graphFile = fs::path(batch["graph"].get<std::string>());
    }
    if (graphFile.empty() && !opt.project.empty()) {
        ProjectPaths project = resolveProject(opt.project);
        if (!project.ok) {
            std::cerr << "arestrix-cli run --batch: " << project.error << "\n";
            return kExitConfig;
        }
        root = project.root;
        graphFile = project.graph;
    }
    if (graphFile.empty()) {
        std::cerr << "arestrix-cli run --batch: informe graph no manifesto ou --project\n";
        return kExitConfig;
    }
    if (graphFile.is_relative()) graphFile = root / graphFile;

    core::Graph graph;
    if (!loadGraph(graphFile, graph, error)) {
        std::cerr << "arestrix-cli run --batch: " << error << "\n";
        return kExitConfig;
    }

    fs::path statePath = opt.stateFile.empty() ? root / ".arestrix" / "batch-state.json" : fs::absolute(opt.stateFile);
    json state = json::object();
    state["items"] = json::object();
    if (opt.resume) {
        json old;
        std::string oldError;
        if (readJsonFile(statePath, old, oldError) && old.is_object() && old.contains("items") && old["items"].is_object()) {
            state["items"] = old["items"];
        }
    }

    json results = json::array();
    bool allOk = true;
    for (size_t i = 0; i < batch["items"].size(); ++i) {
        const json& item = batch["items"][i];
        const std::string id = item.is_object() && item.contains("id") && item["id"].is_string()
            ? item["id"].get<std::string>() : std::to_string(i + 1);
        if (opt.resume && state["items"].contains(id) && state["items"][id].value("ok", false)) {
            if (opt.json) std::cout << json{{"event", "item"}, {"id", id}, {"ok", true}, {"skipped", true}}.dump() << "\n";
            results.push_back(json{{"id", id}, {"ok", true}, {"skipped", true}});
            continue;
        }

        std::map<std::string, std::string> oldEnv;
        bool envOk = true;
        if (item.is_object() && item.contains("env") && item["env"].is_object()) {
            for (auto it = item["env"].begin(); it != item["env"].end(); ++it) {
                if (!it->is_string() || !validEnvName(it.key())) { envOk = false; break; }
                oldEnv[it.key()] = platform::getEnv(it.key());
                platform::setProcessEnv(it.key(), it->get<std::string>());
            }
        }
        if (!envOk) {
            for (const auto& [key, value] : oldEnv) platform::setProcessEnv(key, value);
            allOk = false;
            results.push_back(json{{"id", id}, {"ok", false}, {"error", "env invalido"}});
            continue;
        }

        build::BuildEvents ev;
        ev.onPhase = [&](const std::string& phase, const std::string& msg) {
            if (opt.quiet) return;
            if (opt.json) std::cout << json{{"event", "item"}, {"id", id}, {"kind", "phase"}, {"phase", phase}, {"message", msg}}.dump() << "\n";
            else std::cout << "[" << id << "][" << phase << "] " << msg << std::endl;
        };
        ev.onLog = [&](const std::string& line, bool isError) {
            if (opt.quiet) return;
            if (opt.json) std::cout << json{{"event", "item"}, {"id", id}, {"kind", "log"}, {"line", line}, {"error", isError}}.dump() << "\n";
            else std::cout << "[" << id << "] " << line << std::endl;
        };
        ev.onTelemetry = [&](const std::string& line) {
            if (opt.quiet) return;
            if (opt.json) std::cout << json{{"event", "item"}, {"id", id}, {"kind", "telemetry"}, {"raw", line}}.dump() << "\n";
            else std::cout << "[" << id << "][telemetria] " << line << std::endl;
        };

        const std::string oldItemId = platform::getEnv("ARESTRIX_ITEM_ID");
        platform::setProcessEnv("ARESTRIX_ITEM_ID", id);
        BuildOutcome outcome;
        try {
            outcome = executeBuild(graph, root, opt, ev);
        } catch (...) {
            platform::setProcessEnv("ARESTRIX_ITEM_ID", oldItemId);
            throw;
        }
        platform::setProcessEnv("ARESTRIX_ITEM_ID", oldItemId);
        for (const auto& [key, value] : oldEnv) platform::setProcessEnv(key, value);
        const bool ok = outcome.exitCode == 0;
        allOk = allOk && ok;
        state["items"][id] = json{{"ok", ok}, {"exitCode", outcome.exitCode}, {"elapsedMs", outcome.result.elapsedMs}};
        results.push_back(json{{"id", id}, {"ok", ok}, {"exitCode", outcome.exitCode},
                               {"elapsedMs", outcome.result.elapsedMs}, {"error", outcome.error}});
        if (opt.json) std::cout << json{{"event", "item"}, {"id", id}, {"ok", ok},
                                        {"exitCode", outcome.exitCode}, {"elapsedMs", outcome.result.elapsedMs},
                                        {"error", outcome.error}}.dump() << "\n";
        else std::cout << "[" << id << "] " << (ok ? "OK" : "FALHA") << " (" << outcome.result.elapsedMs << " ms)\n";
    }

    std::error_code ec;
    fs::create_directories(statePath.parent_path(), ec);
    std::ofstream stateOut(statePath, std::ios::binary | std::ios::trunc);
    if (stateOut) stateOut << state.dump(2) << "\n";

    json report{{"schema", 1}, {"command", "run-batch"}, {"graph", graphFile.string()},
                {"root", root.string()}, {"success", allOk}, {"items", results}};
    if (opt.json) std::cout << json{{"event", "result"}, {"ok", allOk}, {"graph", graphFile.string()},
                                    {"root", root.string()}, {"items", results}}.dump() << "\n";
    else std::cout << "batch: " << (allOk ? "OK" : "FALHOU") << " (" << results.size() << " itens)\n";
    if (!opt.report.empty()) {
        const fs::path reportPath = fs::absolute(opt.report, ec);
        if (!reportPath.parent_path().empty()) fs::create_directories(reportPath.parent_path(), ec);
        std::ofstream out(reportPath, std::ios::binary | std::ios::trunc);
        if (out) out << report.dump(2) << "\n";
    }
    return allOk ? 0 : kExitRuntime;
}

void applyInteractionAnswers(const Options& opt) {
    if (opt.answersFile.empty()) return;
    fs::path answers = opt.answersFile;
    if (answers.is_relative()) answers = fs::absolute(answers);
    platform::setProcessEnv("ARESTRIX_INTERACTION_ANSWERS", answers.string());
}

int runGraph(const std::vector<std::string>& args, bool genOnly) {
    Options opt;
    std::string parseError;
    if (!parseOptions(args, 1, opt, parseError)) {
        std::cerr << (genOnly ? "arestrix-cli gen: " : "arestrix-cli run: ") << parseError << "\n";
        return kExitUsage;
    }
    if (opt.help) {
        std::cout << (genOnly
            ? "arestrix-cli gen <grafo.json> [--root <pasta>]\n"
            : "arestrix-cli run <grafo.json>|--project <pasta> [--root <pasta>] [--json] [--quiet] [--ci] [--timeout N] [--report FILE] [--answers FILE]\n");
        return 0;
    }
    if (opt.ci) {
        opt.json = true;
        opt.quiet = true;
        opt.noColor = true;
        if (opt.timeoutSeconds == 0) opt.timeoutSeconds = 900;
    }
    applyInteractionAnswers(opt);
    if (!genOnly && !opt.batchFile.empty()) return runBatch(opt);

    fs::path root = opt.root.empty() ? fs::current_path() : fs::absolute(opt.root);
    fs::path graphFile = opt.graph;
    if (!opt.project.empty()) {
        ProjectPaths project = resolveProject(opt.project);
        if (!project.ok) {
            if (opt.json) std::cout << json{{"event", "result"}, {"ok", false}, {"error", project.error}}.dump() << "\n";
            else std::cerr << (genOnly ? "arestrix-cli gen: " : "arestrix-cli run: ") << project.error << "\n";
            return kExitConfig;
        }
        root = project.root;
        if (graphFile.empty()) graphFile = project.graph;
    }
    if (graphFile.empty()) {
        std::cerr << (genOnly ? "arestrix-cli gen: informe um grafo\n" : "arestrix-cli run: informe um grafo ou --project\n");
        return kExitUsage;
    }

    core::Graph graph;
    std::string graphError;
    if (!loadGraph(graphFile, graph, graphError)) {
        if (opt.json) std::cout << json{{"event", "result"}, {"ok", false}, {"error", "Erro ao ler o grafo: " + graphError}}.dump() << "\n";
        else std::cerr << "Erro ao ler o grafo: " << graphError << "\n";
        return kExitUsage;
    }

    if (genOnly) {
        try {
            std::cout << compiler::TaskflowGenerator::generateSource(graph);
            return 0;
        } catch (const std::exception& ex) {
            std::cerr << "Erro ao gerar C++: " << ex.what() << "\n";
            return kExitConfig;
        }
    }

    build::BuildEvents ev;
    ev.onPhase = [&](const std::string& phase, const std::string& msg) {
        if (opt.quiet) return;
        if (opt.json) emitEvent(json{{"event", "phase"}, {"phase", phase}, {"message", msg}}, true);
        else std::cout << "[" << phase << "] " << msg << std::endl;
    };
    ev.onLog = [&](const std::string& line, bool isError) {
        if (opt.quiet) return;
        if (opt.json) emitEvent(json{{"event", "log"}, {"line", line}, {"error", isError}}, true);
        else std::cout << line << std::endl;
    };
    ev.onTelemetry = [&](const std::string& line) {
        if (opt.quiet) return;
        if (!opt.json) {
            std::cout << "[telemetria] " << line << std::endl;
            return;
        }
        auto parsed = jsonutil::tryParse(line);
        if (parsed) emitEvent(json{{"event", "telemetry"}, {"data", *parsed}}, true);
        else emitEvent(json{{"event", "telemetry"}, {"raw", line}}, true);
    };

    BuildOutcome outcome = executeBuild(graph, root, opt, ev);
    const bool success = outcome.exitCode == 0;
    const std::string& error = outcome.error;
    const int exitCode = outcome.exitCode;
    const auto& result = outcome.result;

    json report{{"schema", 1}, {"command", "run"}, {"graph", graphFile.string()}, {"root", root.string()},
                {"success", success}, {"stage", result.stage}, {"exitCode", exitCode},
                {"elapsedMs", result.elapsedMs}, {"error", error}};
    if (opt.json) {
        json out{{"event", "result"}, {"ok", success}, {"exitCode", exitCode}, {"stage", result.stage},
                 {"elapsedMs", result.elapsedMs}, {"graph", graphFile.string()}, {"root", root.string()}};
        if (!error.empty()) out["error"] = error;
        std::cout << out.dump() << "\n";
    } else if (success) {
        std::cout << "[OK] Pipeline concluido em " << result.elapsedMs << " ms" << std::endl;
    } else {
        std::cerr << "[FALHA:" << (outcome.timeoutHit ? "timeout" : result.stage) << "] " << error << std::endl;
    }

    if (!opt.report.empty()) {
        std::error_code ec;
        const fs::path reportPath = fs::absolute(opt.report, ec);
        if (!reportPath.parent_path().empty()) fs::create_directories(reportPath.parent_path(), ec);
        std::ofstream out(reportPath, std::ios::binary | std::ios::trunc);
        if (out) out << report.dump(2) << "\n";
        else std::cerr << "aviso: nao foi possivel gravar o relatorio: " << reportPath.string() << "\n";
    }
    return exitCode;
}

int runCompletion(const std::vector<std::string>& args) {
    if (args.size() < 2 || args[1] == "--help" || args[1] == "-h") {
        std::cout << "arestrix-cli completion powershell|bash|zsh\n";
        return args.size() < 2 ? kExitUsage : 0;
    }
    const std::string shell = args[1];
    const std::string commands = "run gen check doctor env memory mcp project version completion";
    if (shell == "powershell" || shell == "pwsh") {
        std::cout <<
            "Register-ArgumentCompleter -Native -CommandName arestrix-cli -ScriptBlock {\n"
            "    param($wordToComplete, $commandAst, $cursorPosition)\n"
            "    '" << commands << "'.Split(' ') | Where-Object { $_ -like \"$wordToComplete*\" } |\n"
            "        ForEach-Object { [System.Management.Automation.CompletionResult]::new($_, $_, 'ParameterValue', $_) }\n"
            "}\n";
        return 0;
    }
    if (shell == "bash") {
        std::cout <<
            "_arestrix_cli() {\n"
            "  local cur=\"${COMP_WORDS[COMP_CWORD]}\"\n"
            "  COMPREPLY=( $(compgen -W \"" << commands << "\" -- \"$cur\") )\n"
            "}\n"
            "complete -F _arestrix_cli arestrix-cli\n";
        return 0;
    }
    if (shell == "zsh") {
        std::cout <<
            "#compdef arestrix-cli\n"
            "_arestrix_cli() {\n"
            "  compadd " << commands << "\n"
            "}\n"
            "compdef _arestrix_cli arestrix-cli\n";
        return 0;
    }
    std::cerr << "arestrix-cli completion: shell desconhecido: " << shell << "\n";
    return kExitUsage;
}

} // namespace

int runCompress(const std::vector<std::string>& args) {
    using namespace taskforge::rt::compress;

    // Diagnostico da maquina: qual artefato do Kompress faz sentido aqui.
    if (args.size() >= 2 && args[1] == "--status") {
        const auto profile = detectMachineProfile(defaultProseModelDir());
        const auto recommendation = recommendProseVariant(profile);
        json out = json::object();
        out["cpuThreads"] = profile.cpuThreads;
        out["ramTotalMB"] = profile.ramTotalMB;
        out["ramFreeMB"] = profile.ramFreeMB;
        out["diskFreeMB"] = profile.diskFreeMB;
        out["dmlAvailable"] = profile.dmlAvailable;
        out["dmlDevice"] = profile.dmlDevice;
#ifdef ARESTRIX_WITH_ONNX
        out["onnx"] = true;
#else
        out["onnx"] = false;
#endif
#ifdef ARESTRIX_WITH_ONNX_DML
        out["dmlBuild"] = true;
#else
        out["dmlBuild"] = false;
#endif
        json gpus = json::array();
        for (const auto& gpu : profile.gpus) {
            gpus.push_back(json{{"index", gpu.index},
                                {"name", gpu.name},
                                {"vramMB", gpu.vramMB},
                                {"vendor", gpu.vendor}});
        }
        out["gpus"] = std::move(gpus);
        out["recommended"] = recommendation.variant;
        out["reason"] = recommendation.reason;
        out["sizeMB"] = proseModelSizeMB(recommendation.variant);
        const bool asJson = std::find(args.begin(), args.end(), "--json") != args.end();
        if (asJson) {
            std::cout << out.dump(2) << "\n";
        } else {
            std::cout << "cpu: " << profile.cpuThreads << " nucleos\n";
            std::cout << "ram: " << profile.ramTotalMB << " MB total, " << profile.ramFreeMB << " MB livre\n";
            std::cout << "disco livre: " << profile.diskFreeMB << " MB\n";
            for (const auto& gpu : profile.gpus) {
                std::cout << "gpu " << gpu.index << ": " << gpu.name << " (" << gpu.vendor << ", "
                          << gpu.vramMB << " MB dedicados)"
                          << (gpu.index == profile.dmlDevice ? " [escolhida]" : "") << "\n";
            }
            if (!profile.gpus.empty()) {
                std::cout << "directml: " << (profile.dmlAvailable ? "disponivel" : "indisponivel")
                          << "\n";
            }
#ifndef ARESTRIX_WITH_ONNX
            std::cout << "prosa (onnx): desabilitada neste build\n";
#endif
            std::cout << "recomendado: " << recommendation.variant
                      << " (" << proseModelSizeMB(recommendation.variant) << " MB, motivo: "
                      << recommendation.reason << ")\n";
        }
        return 0;
    }

    if (args.size() < 2 || args[1].empty() || args[1].rfind("--", 0) == 0) {
        std::cerr << "uso: arestrix-cli compress <arquivo>|--status [--prose] [--model-dir <pasta>] [--json]\n";
        return kExitUsage;
    }

    const fs::path file = args[1];
    bool asJson = false;
    bool withProse = false;
    std::string modelDir = defaultProseModelDir();
    for (size_t i = 2; i < args.size(); ++i) {
        if (args[i] == "--json") asJson = true;
        else if (args[i] == "--prose") withProse = true;
        else if (args[i] == "--model-dir" && i + 1 < args.size()) modelDir = args[++i];
        else {
            std::cerr << "opcao desconhecida: " << args[i] << "\n";
            return kExitUsage;
        }
    }

    std::ifstream in(file, std::ios::binary);
    if (!in) {
        std::cerr << "nao foi possivel abrir: " << file.string() << "\n";
        return kExitRuntime;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    const Classification classification = classifyContent(text);
    const ContentKind kind = classification.kind;
    CompressResult result;
    result.bytesBefore = text.size();
    result.bytesAfter = text.size();
    result.text = text;
    std::string compressor = "none";
    std::string provider;

    switch (kind) {
        case ContentKind::Json:
            result = crushJson(text, JsonOptions{});
            compressor = "json";
            break;
        case ContentKind::Log:
            result = compressLog(text, LogOptions{});
            compressor = "log";
            break;
        case ContentKind::Code:
            result = compressCode(text, CodeOptions{});
            compressor = "code";
            break;
        case ContentKind::Prose:
            if (withProse) {
                auto tokenizer = ProseTokenizer::fromJsonFile((fs::path(modelDir) / "tokenizer.json").string());
                auto model = tokenizer ? loadProseModel(modelDir) : nullptr;
                if (tokenizer && model && model->available()) {
                    result = compressProse(text, *tokenizer, *model, ProseOptions{});
                    compressor = "prose";
                    provider = model->provider();
                } else {
                    std::cerr << "modelo de prosa indisponivel em " << modelDir << "\n";
                }
            }
            break;
        case ContentKind::Skip:
            break;
    }

    const size_t tokensBefore = estimateTokens(text);
    const size_t tokensAfter = estimateTokens(result.text);
    const double ratio = text.empty() ? 1.0 : static_cast<double>(result.text.size()) / static_cast<double>(text.size());

    if (asJson) {
        json out = json::object();
        out["file"] = file.string();
        out["kind"] = contentKindName(kind);
        out["compressor"] = compressor;
        out["provider"] = provider;
        out["changed"] = result.changed;
        out["bytesBefore"] = static_cast<int64_t>(text.size());
        out["bytesAfter"] = static_cast<int64_t>(result.text.size());
        out["ratio"] = ratio;
        out["tokensBefore"] = static_cast<int64_t>(tokensBefore);
        out["tokensAfter"] = static_cast<int64_t>(tokensAfter);
        out["text"] = result.text;
        std::cout << out.dump(2) << "\n";
    } else {
        std::cout << "arquivo: " << file.string() << "\n";
        std::cout << "tipo: " << contentKindName(kind) << " · compressor: " << compressor;
        if (!provider.empty()) std::cout << " · provedor: " << provider;
        std::cout << "\n";
        std::cout << "bytes: " << text.size() << " -> " << result.text.size()
                  << " (razao " << ratio << ")\n";
        std::cout << "tokens: ~" << tokensBefore << " -> ~" << tokensAfter << "\n";
        if (!result.changed) {
            std::cout << "sem ganho suficiente; texto original mantido\n";
        } else {
            std::cout << "preview:\n" << result.text.substr(0, 400) << "\n";
        }
    }
    return 0;
}

int runVerifyRunner(const std::vector<std::string>& args) {
    if (args.size() < 2 || args[1] == "--help" || args[1] == "-h") {
        std::cout << "arestrix-cli verify-runner <runner_manifest.json> "
                     "[--public-key <hex> | --public-key-file <arquivo>] [--required] [--json]\n";
        return args.size() < 2 ? kExitUsage : 0;
    }

    const std::string manifest = args[1];
    std::string publicKey;
    bool required = false;
    bool asJson = false;
    for (size_t i = 2; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--public-key" && i + 1 < args.size()) {
            publicKey = args[++i];
        } else if (arg == "--public-key-file" && i + 1 < args.size()) {
            std::ifstream in(args[++i]);
            if (!in.is_open()) {
                std::cerr << "Nao foi possivel abrir a chave publica: " << args[i] << "\n";
                return kExitConfig;
            }
            std::stringstream ss;
            ss << in.rdbuf();
            publicKey = ss.str();
        } else if (arg == "--required") {
            required = true;
        } else if (arg == "--json") {
            asJson = true;
        } else {
            std::cerr << "Opcao desconhecida em verify-runner: " << arg << "\n";
            return kExitUsage;
        }
    }

    const auto trim = [](const std::string& value) {
        const auto first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return std::string();
        const auto last = value.find_last_not_of(" \t\r\n");
        return value.substr(first, last - first + 1);
    };
    publicKey = trim(publicKey);
    if (publicKey.empty()) {
        if (const char* envKey = ::taskforge::platform::getEnvCStr("ARESTRIX_RUNNER_PUBLIC_KEY")) {
            publicKey = trim(envKey);
        }
    }

    std::string error;
    const bool ok = taskforge::project::RunnerSecurity::verifyPackage(manifest, publicKey, required, error);
    if (asJson) {
        std::cout << taskforge::Json{{"ok", ok}, {"error", error}, {"manifest", manifest}}.dump() << "\n";
    } else if (ok) {
        std::cout << "Assinatura valida: " << manifest << "\n";
    } else {
        std::cerr << "Falha na verificacao do runner: " << error << "\n";
    }
    return ok ? 0 : kExitPreflight;
}

int runRunnerKeygen(const std::vector<std::string>& args) {
    const bool asJson = std::find(args.begin() + 1, args.end(), "--json") != args.end();
    std::string error;
    const std::string seed = taskforge::project::RunnerSecurity::generateEd25519Seed(error);
    if (seed.empty()) {
        std::cerr << "Falha ao gerar a chave: " << error << "\n";
        return kExitRuntime;
    }
    const std::string publicKey = taskforge::project::RunnerSecurity::ed25519PublicKey(seed, error);
    if (publicKey.empty()) {
        std::cerr << "Falha ao derivar a chave publica: " << error << "\n";
        return kExitRuntime;
    }
    if (asJson) {
        std::cout << taskforge::Json{{"seed", seed}, {"publicKey", publicKey}}.dump() << "\n";
    } else {
        std::cout << "seed=" << seed << "\n";
        std::cout << "publicKey=" << publicKey << "\n";
        std::cout << "Guarde a seed fora do repositorio e distribua apenas a chave publica.\n";
    }
    return 0;
}

int runSignRunner(const std::vector<std::string>& args) {
    if (args.size() < 2 || args[1] == "--help" || args[1] == "-h") {
        std::cout << "arestrix-cli sign-runner <runner_manifest.json> "
                     "[--key <hex> | --key-file <arquivo>] [--algorithm ed25519|hmac-sha256] "
                     "[--issuer <nome>] [--key-id <id>] [--required] [--json]\n";
        return args.size() < 2 ? kExitUsage : 0;
    }

    const std::string manifest = args[1];
    std::string key;
    std::string algorithm = "ed25519";
    std::string issuer = "Arestrix Enterprise Security";
    std::string keyId = "corp-signing-key-1";
    bool required = false;
    bool asJson = false;

    const auto trim = [](const std::string& value) {
        const auto first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return std::string();
        const auto last = value.find_last_not_of(" \t\r\n");
        return value.substr(first, last - first + 1);
    };

    for (size_t i = 2; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--key" && i + 1 < args.size()) {
            key = args[++i];
        } else if (arg == "--key-file" && i + 1 < args.size()) {
            std::ifstream in(args[++i]);
            if (!in.is_open()) {
                std::cerr << "Nao foi possivel abrir a chave: " << args[i] << "\n";
                return kExitConfig;
            }
            std::stringstream ss;
            ss << in.rdbuf();
            key = ss.str();
        } else if (arg == "--algorithm" && i + 1 < args.size()) {
            algorithm = args[++i];
        } else if (arg == "--issuer" && i + 1 < args.size()) {
            issuer = args[++i];
        } else if (arg == "--key-id" && i + 1 < args.size()) {
            keyId = args[++i];
        } else if (arg == "--required") {
            required = true;
        } else if (arg == "--json") {
            asJson = true;
        } else {
            std::cerr << "Opcao desconhecida em sign-runner: " << arg << "\n";
            return kExitUsage;
        }
    }

    key = trim(key);
    if (key.empty()) {
        if (const char* envKey = ::taskforge::platform::getEnvCStr("ARESTRIX_RUNNER_SIGNING_KEY")) {
            key = trim(envKey);
        } else if (const char* envFile = ::taskforge::platform::getEnvCStr("ARESTRIX_RUNNER_SIGNING_KEY_FILE")) {
            std::ifstream in(envFile);
            if (in.is_open()) {
                std::stringstream ss;
                ss << in.rdbuf();
                key = trim(ss.str());
            }
        }
    }
    if (key.empty()) {
        std::cerr << "Chave de assinatura ausente. Use --key/--key-file ou ARESTRIX_RUNNER_SIGNING_KEY.\n";
        return kExitConfig;
    }

    auto result = taskforge::project::RunnerSecurity::signPackage(
        manifest, key, algorithm, issuer, keyId, required);
    if (asJson) {
        std::cout << taskforge::Json{
            {"ok", result.ok},
            {"error", result.error},
            {"algorithm", result.algorithm},
            {"issuer", result.issuer},
            {"publicKey", result.publicKey},
            {"signature", result.signature},
            {"packageHash", result.packageHash},
            {"signedAt", result.signedAt}
        }.dump() << "\n";
    } else if (result.ok) {
        std::cout << "Assinatura criada: " << manifest << "\n";
        std::cout << "publicKey=" << result.publicKey << "\n";
        std::cout << "packageHash=" << result.packageHash << "\n";
    } else {
        std::cerr << "Falha ao assinar: " << result.error << "\n";
    }
    return result.ok ? 0 : kExitRuntime;
}

int runCli(int argc, char** argv) {
    bool noUserEnv = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--no-user-env") noUserEnv = true;
    }
    if (!noUserEnv) platform::loadPersistedUserEnv();
    if (argc < 2) {
        printHelp();
        return 0;
    }
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--no-user-env") continue;
        args.emplace_back(argv[i]);
    }
    if (args.empty()) {
        printHelp();
        return 0;
    }

    if (args[0] == "--version" || args[0] == "-V" || args[0] == "version") {
        bool asJson = std::find(args.begin() + 1, args.end(), "--json") != args.end();
        printVersion(asJson);
        return 0;
    }
    if (args[0] == "--help" || args[0] == "-h" || args[0] == "help") {
        printHelp();
        return 0;
    }
    if (args[0] == "env") return runEnv(args);
    if (args[0] == "check") return runCheck(args);
    if (args[0] == "doctor") return runDoctor(args);
    if (args[0] == "memory") return runMemory(args);
    if (args[0] == "mcp") return runMcp(args);
    if (args[0] == "project") return runProject(args);
    if (args[0] == "verify-runner") return runVerifyRunner(args);
    if (args[0] == "sign-runner") return runSignRunner(args);
    if (args[0] == "runner-keygen") return runRunnerKeygen(args);
    if (args[0] == "completion") return runCompletion(args);
    if (args[0] == "run") return runGraph(args, false);
    if (args[0] == "gen") return runGraph(args, true);
    if (args[0] == "compress") return runCompress(args);

    std::cerr << "arestrix-cli: comando desconhecido: " << args[0] << "\n\n";
    printHelp();
    return kExitUsage;
}

} // namespace cli
} // namespace taskforge
