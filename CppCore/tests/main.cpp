// Testes do nucleo C++ do Arestrix (sem framework externo).
// Executar: ctest --test-dir build  (ou ./build/arestrix_tests)

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <chrono>
#include <vector>

#include "compiler/TaskflowGenerator.hpp"
#include "mcp/McpClient.hpp"
#include "rt/CreditAuditExecutor.hpp"
#include "core/Graph.hpp"
#include "memory/MemoryStore.hpp"
#include "memory/MemoryService.hpp"
#include "memory/MemorySanitizer.hpp"
#include "memory/MemoryExtractor.hpp"
#include "memory/EmbeddingProvider.hpp"
#include "memory/MemoryConsolidator.hpp"
#include "memory/MemoryIndexer.hpp"
#include "memory/MemoryInstitutionApi.hpp"
#include "memory/MemoryInstitutionService.hpp"
#include "memory/MemoryPlaybookCompiler.hpp"
#include "memory/MemoryPredicates.hpp"
#include "memory/MemoryCatalog.hpp"
#include "memory/MemoryCanonicalizer.hpp"
#include "memory/MemoryAbProtocol.hpp"
#include "memory/MemoryRanker.hpp"
#include "memory/EmbeddingProvider.hpp"
#include "memory/MemoryClaimExtractor.hpp"
#include "memory/MemoryGate.hpp"
#include "memory/MemoryFacets.hpp"
#include "memory/MemoryAnchors.hpp"
#include "memory/MemoryBridges.hpp"
#include "memory/MemoryPaths.hpp"
#include "memory/MemorySources.hpp"
#include "memory/MemoryTraversal.hpp"
#include "memory/MemoryVectorIndex.hpp"
#include "platform/Process.hpp"
#include "project/OpenableFiles.hpp"
#include "project/ProjectArchive.hpp"
#include "libraries/GitHubSource.hpp"
#include "libraries/LibraryCatalog.hpp"
#include "libraries/LibraryMcpServer.hpp"
#include "project/GitSyncService.hpp"
#include "project/MemoryDatabaseGuard.hpp"
#include "sqlite3.h"
#include "project/RunnerService.hpp"
#include "project/CorporateVault.hpp"
#include "project/RunnerSecurity.hpp"
#include "project/RunnerPackaging.hpp"
#include "assistant/AssistantSession.hpp"
#include "assistant/AssistantTools.hpp"
#include "assistant/GraphDocument.hpp"
#include "rt/ArtifactValidation.hpp"
#include "rt/ContextCompactor.hpp"
#include "rt/ModelClient.hpp"
#include "rt/ModelRouter.hpp"
#include "rt/MemoryFailure.hpp"
#include "rt/Runtime.hpp"
#include "rt/AsyncCalls.hpp"
#include "rt/CallGraph.hpp"
#include "rt/Interaction.hpp"
#include "rt/Notification.hpp"
#include "local/LocalRuntime.hpp"
#include "gateway/GatewayStore.hpp"
#include "rt/Decision.hpp"
#include "rt/Http.hpp"
#include "rt/NetGuard.hpp"
#include "rt/McpTools.hpp"
#include "rt/McpVertex.hpp"
#include "rt/compress/ContentRouter.hpp"
#include "rt/compress/SmartCrusher.hpp"
#include "rt/compress/LogCompressor.hpp"
#include "rt/compress/CodeCompressor.hpp"
#include "rt/compress/CcrStore.hpp"
#include "rt/compress/ProseTokenizer.hpp"
#include "rt/compress/ProseModel.hpp"
#include "rt/compress/ProseModelInstaller.hpp"
#include "rt/compress/ProseCompressor.hpp"
#include "rt/compress/ProseRecommendation.hpp"
#include "rt/compress/ContextCompressor.hpp"
#include "native/NativeTools.hpp"
#include "rt/Runtime.hpp"
#include "rt/Trace.hpp"
#include "rt/Tools.hpp"
#include "search/ProjectSearch.hpp"
#include "search/SynonymAgent.hpp"
#include "search/Synonyms.hpp"
#include "sandbox/DockerSandboxDriver.hpp"
#include "sandbox/SandboxManager.hpp"
#include "util/Json.hpp"

namespace fs = std::filesystem;
using json = taskforge::Json;

static int g_failed = 0;
static int g_total = 0;

// Provider deterministico para testar o caminho hibrido sem rede/modelo real.
class TopicTestEmbeddingProvider : public taskforge::memory::IEmbeddingProvider {
public:
    bool available() const override { return true; }
    std::string modelId() const override { return "test-topic-3"; }
    int dim() const override { return 3; }

    bool embed(const std::vector<std::string>& texts, bool,
               std::vector<taskforge::memory::Embedding>& out, std::string& error) override {
        ++calls;
        out.clear();
        for (const auto& original : texts) {
            std::string text = original;
            std::transform(text.begin(), text.end(), text.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            auto has = [&](const char* needle) { return text.find(needle) != std::string::npos; };
            float design = (has("fonte") || has("font") || has("tipografia") ||
                            has("legibilidade") || has("contraste") || has("kerning") ||
                            has("design")) ? 1.0f : 0.0f;
            float failure = (has("erro") || has("falha") || has("rede") || has("error")) ? 1.0f : 0.0f;
            float drawing = (has("svg") || has("desenho") || has("vetor")) ? 1.0f : 0.0f;
            if (design == 0.0f && failure == 0.0f && drawing == 0.0f) design = 0.1f;
            taskforge::memory::Embedding embedding;
            embedding.model = modelId();
            embedding.values = {design, failure, drawing};
            embedding.dim = 3;
            out.push_back(std::move(embedding));
        }
        if (out.size() != texts.size()) {
            error = "quantidade incorreta";
            return false;
        }
        return true;
    }

    int calls = 0;
};

#define CHECK(cond)                                                                   \
    do {                                                                              \
        ++g_total;                                                                    \
        if (!(cond)) {                                                                \
            ++g_failed;                                                               \
            std::cerr << "  FALHOU: " #cond " (" << __FILE__ << ":" << __LINE__ << ")\n"; \
        }                                                                             \
    } while (0)

#define TEST(name) static void name(); static struct Reg_##name { Reg_##name() { tests().push_back({#name, &name}); } } reg_##name; static void name()

struct TestCase { const char* name; void (*fn)(); };
static std::vector<TestCase>& tests() { static std::vector<TestCase> t; return t; }

static fs::path makeTempDir(const std::string& tag) {
    fs::path p = fs::temp_directory_path() / ("arestrix-test-" + tag + "-" + std::to_string(std::rand()));
    fs::create_directories(p);
    return p;
}

// Fase 0: monta um banco a partir de um script SQL versionado.
static void execSqlFile(sqlite3* db, const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("fixture SQL ausente: " + path.string());
    std::string sql((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    char* error = nullptr;
    if (sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &error) != SQLITE_OK) {
        std::string message = error ? error : "erro SQL";
        sqlite3_free(error);
        throw std::runtime_error("fixture SQL falhou em " + path.string() + ": " + message);
    }
}

static void loadFixtureDb(const fs::path& dir,
                          const fs::path& knowledgePath,
                          const fs::path& telemetryPath) {
    const fs::path fixture = fs::path("tests") / "fixtures" / "memory-v4";
    for (const auto& pair : {std::make_pair(knowledgePath, std::string("knowledge")),
                             std::make_pair(telemetryPath, std::string("telemetry"))}) {
        sqlite3* db = nullptr;
        if (sqlite3_open(pair.first.string().c_str(), &db) != SQLITE_OK) {
            if (db) sqlite3_close(db);
            throw std::runtime_error("nao foi possivel abrir " + pair.first.string());
        }
        try {
            execSqlFile(db, fixture / "schema.sql");
            execSqlFile(db, fixture / ("seed-" + pair.second + ".sql"));
        } catch (...) {
            sqlite3_close(db);
            throw;
        }
        sqlite3_close(db);
    }
    (void)dir;
}

// ---------------------------------------------------------------------------
// JSON (simdjson)
// ---------------------------------------------------------------------------
TEST(json_parses_all_types) {
    auto j = taskforge::jsonutil::parse(R"({"a":1,"b":-2,"c":3.5,"d":"xé\n","e":[true,false,null],"f":{"g":18446744073709551615}})");
    CHECK(j["a"] == 1);
    CHECK(j["b"] == -2);
    CHECK(j["c"].get<double>() == 3.5);
    CHECK(j["d"].get<std::string>() == "x\xC3\xA9\n");
    CHECK(j["e"].size() == 3 && j["e"][0] == true && j["e"][2].is_null());
    CHECK(j["f"]["g"].get<uint64_t>() == 18446744073709551615ull);
}

TEST(json_rejects_invalid) {
    CHECK(!taskforge::jsonutil::tryParse("{\"a\":"));
    CHECK(!taskforge::jsonutil::tryParse(""));
    bool threw = false;
    try { taskforge::jsonutil::parse("{oops}"); } catch (const std::exception&) { threw = true; }
    CHECK(threw);
}

TEST(json_graph_roundtrip) {
    taskforge::core::Graph g;
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "G"}, {"description", "d"}, {"targetStandard", "C++20"},
                      {"compilerConfig", {{"compiler", "msvc"}, {"cppStandard", "C++20"}, {"buildSystem", "cmake"},
                                          {"taskflowIncludePath", "x"}, {"outputBinaryName", "o"},
                                          {"enableOpenMP", false}, {"enableCuda", false}, {"extraFlags", json::array()}}},
                      {"version", "1"}, {"projectId", "p"}}},
        {"nodes", json::array({{{"id", "n1"}, {"label", "A"}, {"type", "static"}, {"position", {{"x", 1}, {"y", 2}}},
                                {"inputs", json::array()}, {"outputs", json::array()}, {"parameters", json::object()}}})},
        {"edges", json::array()}};
    g.fromJson(taskforge::jsonutil::parse(schema.dump()));
    CHECK(g.getNodes().size() == 1);
    CHECK(g.getNodes().at("n1").label == "A");
}

TEST(json_value_construction_and_dump) {
    using taskforge::Json;
    Json o = {{"b", 2}, {"a", "x"}, {"list", Json::array({1, 2, 3})}, {"nested", {{"k", true}}}, {"n", nullptr}};
    CHECK(o.is_object() && o.size() == 5);
    CHECK(o.dump() == R"({"a":"x","b":2,"list":[1,2,3],"n":null,"nested":{"k":true}})");   // chaves ordenadas
    CHECK(Json::parse(o.dump()) == o);                                                       // round-trip
    CHECK(Json::array({1, "a"}).is_array());
    CHECK(Json::array().dump() == "[]" && Json::object().dump() == "{}");
    CHECK(o.dump(2).find("\n  \"a\": \"x\"") != std::string::npos);

    Json d = 3.0;
    CHECK(d.dump() == "3.0");                         // preserva o tipo decimal
    CHECK(Json::parse(d.dump()).type() == Json::Type::Double);
    CHECK(Json(18446744073709551615ull).dump() == "18446744073709551615");
    CHECK(Json(-5).dump() == "-5");
}

TEST(json_access_and_conversion) {
    using taskforge::Json;
    Json j = Json::parse(R"({"s":"txt","i":7,"f":2.5,"b":true,"arr":["a","b"],"m":{"x":"1","y":"2"},"nul":null})");
    CHECK(j.value("s", "") == "txt");
    CHECK(j.value("ausente", "padrao") == "padrao");
    CHECK(j.value("nul", 9) == 9);                    // null -> padrao
    CHECK(j.value("i", 0) == 7 && j.value("f", 0.0) == 2.5 && j.value("b", false));
    CHECK(j["arr"][1] == "b" && j["arr"][0].get<std::string>() == "a");
    CHECK(j["arr"].get<std::vector<std::string>>().size() == 2);
    CHECK((j["m"].get<std::map<std::string, std::string>>().at("y") == "2"));
    CHECK(!j.contains("zzz") && j.contains("s"));
    CHECK(j["ausente"].is_null());                     // const: nao cria chave
    bool threw = false;
    try { j.at("zzz"); } catch (const taskforge::JsonError&) { threw = true; }
    CHECK(threw);
    threw = false;
    try { j["s"].get<int>(); } catch (const taskforge::JsonError&) { threw = true; }
    CHECK(threw);

    int count = 0;
    for (const auto& e : j["arr"]) { (void)e; ++count; }
    for (auto it = j["m"].begin(); it != j["m"].end(); ++it) { CHECK(!it.key().empty()); ++count; }
    CHECK(count == 4);

    Json w;
    w["novo"]["fundo"] = 1;                            // null vira objeto
    w["lista"].push_back("x");
    CHECK(w.dump() == R"({"lista":["x"],"novo":{"fundo":1}})");
    CHECK(w.erase("lista") == 1 && !w.contains("lista"));
}

TEST(json_string_escaping_and_invalid_utf8) {
    using taskforge::Json;
    Json s = std::string("aspas\" barra\\ nl\n tab\t ctl\x01 acentu\xC3\xA7\xC3\xA3o");
    std::string text = s.dump();
    CHECK(Json::parse(text) == s);                    // volta identico
    CHECK(text.find("\\u0001") != std::string::npos);
    // bytes invalidos (ex.: saida binaria de um comando) viram U+FFFD em vez de gerar JSON invalido
    Json bad = std::string("ok\xFF\xFE fim \xC3");
    CHECK(taskforge::jsonutil::tryParse(bad.dump()).has_value());
    CHECK(bad.dump().find("\\ufffd") != std::string::npos);
}

TEST(json_enum_and_struct_conversion) {
    using taskforge::Json;
    taskforge::core::Port p;
    p.id = "i"; p.name = "n"; p.direction = taskforge::core::PortDirection::Output; p.type = taskforge::core::PortType::Data;
    Json j = p;                                        // to_json por ADL
    CHECK(j["direction"] == "output" && j["type"] == "data");
    auto back = j.get<taskforge::core::Port>();
    CHECK(back.direction == taskforge::core::PortDirection::Output && back.conditionBranchIndex == -1);
    std::vector<taskforge::core::Port> ports{p, p};
    CHECK(Json(ports).size() == 2);
    CHECK(Json(ports).get<std::vector<taskforge::core::Port>>().size() == 2);
}

// ---------------------------------------------------------------------------
// Confinamento de caminhos
// ---------------------------------------------------------------------------
TEST(workspace_confinement) {
    fs::path root = makeTempDir("ws");
    using taskforge::rt::resolveInWorkspace;
    CHECK(resolveInWorkspace(root, "workspace/scene.svg").has_value());
    CHECK(resolveInWorkspace(root, "a/b/../c.txt").has_value());
    CHECK(!resolveInWorkspace(root, "../fora.txt"));
    CHECK(!resolveInWorkspace(root, "a/../../fora.txt"));
    CHECK(!resolveInWorkspace(root, ""));
    CHECK(!resolveInWorkspace(root, (root.parent_path() / "outro.txt").string()));
    CHECK(resolveInWorkspace(root, (root / "dentro.txt").string()).has_value());
    CHECK(!resolveInWorkspace(root, "arquivo.txt:stream"));
    fs::remove_all(root);
}

// ---------------------------------------------------------------------------
// Ferramentas dos agentes
// ---------------------------------------------------------------------------
TEST(tools_read_write_edit) {
    fs::path root = makeTempDir("tools");
    taskforge::rt::ToolContext ctx;
    ctx.workspaceRoot = root;
    ctx.allowed = {"read", "write", "edit"};

    auto w = taskforge::rt::executeTool(ctx, "write", {{"path", "workspace/a.txt"}, {"content", "ola mundo"}});
    CHECK(!w.isError);
    auto r = taskforge::rt::executeTool(ctx, "read", {{"path", "workspace/a.txt"}});
    CHECK(!r.isError && r.content == "ola mundo");
    auto e = taskforge::rt::executeTool(ctx, "edit", {{"path", "workspace/a.txt"}, {"old_text", "mundo"}, {"new_text", "Arestrix"}});
    CHECK(!e.isError);
    CHECK(taskforge::rt::executeTool(ctx, "read", {{"path", "workspace/a.txt"}}).content == "ola Arestrix");

    CHECK(taskforge::rt::executeTool(ctx, "write", {{"path", "../escape.txt"}, {"content", "x"}}).isError);
    CHECK(taskforge::rt::executeTool(ctx, "bash", {{"command", "echo oi"}}).isError);   // nao autorizada
    fs::remove_all(root);
}

TEST(memory_tool_enforces_quota_and_charset) {
    using taskforge::memory::MemoryService;
    const fs::path dir = makeTempDir("memory-tool-quota");
    const fs::path db = dir / "memory.db";
    const std::string pId = "memory-tool-quota";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, db.string()));

    taskforge::rt::ToolContext ctx;
    ctx.projectId = pId;
    ctx.agentId = "agente";
    ctx.runId = "run-quota";
    ctx.memoryWriteEnabled = true;
    ctx.memoryDomains = {"teste"};
    ctx.memoryMaxLessonsPerRun = 2;
    ctx.memoryMaxLessonChars = 100;
    ctx.allowed = {"memory_propose_lesson"};

    // Dominio nao autorizado continua bloqueado.
    auto domainErr = taskforge::rt::executeTool(ctx, "memory_propose_lesson",
        {{"domain", "outro"}, {"rule", "curta"}, {"trigger", "manual"}});
    CHECK(domainErr.isError);
    CHECK(ctx.memoryLessonsWritten == 0);

    // Regra acima do limite de caracteres.
    ctx.memoryMaxLessonsPerRun = 5;
    auto longErr = taskforge::rt::executeTool(ctx, "memory_propose_lesson",
        {{"domain", "teste"}, {"rule", std::string(130, 'x')}, {"trigger", "manual"}});
    CHECK(longErr.isError);
    CHECK(ctx.memoryLessonsWritten == 0);

    // Duas licoes passam; a terceira e bloqueada pelo limite por execucao.
    ctx.memoryMaxLessonChars = 1000;
    ctx.memoryMaxLessonsPerRun = 2;
    ++ctx.toolCallSeq;
    CHECK(!taskforge::rt::executeTool(ctx, "memory_propose_lesson",
        {{"domain", "teste"}, {"rule", "regra-um"}, {"trigger", "manual"}}).isError);
    ++ctx.toolCallSeq;
    CHECK(!taskforge::rt::executeTool(ctx, "memory_propose_lesson",
        {{"domain", "teste"}, {"rule", "regra-dois"}, {"trigger", "manual"}}).isError);
    CHECK(ctx.memoryLessonsWritten == 2);
    // Repeticao da mesma chave de operacao devolve a proposta existente.
    ctx.memoryMaxLessonsPerRun = 3;
    ctx.toolCallSeq = 2;
    CHECK(!taskforge::rt::executeTool(ctx, "memory_propose_lesson",
        {{"domain", "teste"}, {"rule", "regra-dois"}, {"trigger", "manual"}}).isError);
    CHECK(memory.listProposals(pId, "pending", 10).size() == 2);
    ctx.memoryMaxLessonsPerRun = 2;
    auto limitErr = taskforge::rt::executeTool(ctx, "memory_propose_lesson",
        {{"domain", "teste"}, {"rule", "regra-tres"}, {"trigger", "manual"}});
    CHECK(limitErr.isError);
    CHECK(limitErr.content.find("Limite de licoes") != std::string::npos);
    CHECK(memory.activeLessonCount(pId) == 0);
    CHECK(memory.listProposals(pId, "pending", 10).size() == 2);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(tool_bash_host) {
    fs::path root = makeTempDir("bash");
    taskforge::rt::ToolContext ctx;
    ctx.workspaceRoot = root;
    ctx.allowed = {"bash"};
    ctx.sandbox.isolation = taskforge::sandbox::IsolationType::HostDirect;
    ctx.sandbox.timeoutSeconds = 20;
    auto r = taskforge::rt::executeTool(ctx, "bash", {{"command", "echo arestrix-ok"}});
    CHECK(!r.isError);
    CHECK(r.content.find("arestrix-ok") != std::string::npos);
    fs::remove_all(root);
}

TEST(sandbox_fails_closed_without_fallback) {
    taskforge::sandbox::ExecutionParams p;
    p.command = "echo oi";
    p.useShell = true;
    p.policy.isolation = taskforge::sandbox::IsolationType::MicroVM;   // WSL2 ausente em CI/Linux
    p.policy.allowFallbackToHost = false;
    auto& mgr = taskforge::sandbox::SandboxManager::instance();
    if (!mgr.isAvailable(taskforge::sandbox::IsolationType::MicroVM)) {
        auto res = mgr.execute(p);
        CHECK(!res.isSuccess());
        CHECK(!res.errorMessage.empty());
    }
}

TEST(docker_args_are_hardened) {
    taskforge::sandbox::DockerSandboxDriver d("img:test");
    taskforge::sandbox::ExecutionParams p;
    p.command = "ls";
    p.useShell = true;
    p.workingDir = fs::temp_directory_path().string();
    p.policy.network = taskforge::sandbox::NetworkAccess::EgressLlmOnly;
    p.policy.readWriteMounts = {"../fora"};      // tentativa de escapar do workspace
    auto args = d.buildDockerArgs(p);
    auto has = [&](const std::string& s) { for (auto& a : args) if (a == s) return true; return false; };
    CHECK(has("--cap-drop=ALL"));
    CHECK(has("--network=none"));
    CHECK(has("--read-only"));
    for (auto& a : args) CHECK(a.find("fora:/workspace") == std::string::npos);
}

TEST(process_streams_and_times_out) {
    taskforge::platform::ProcessSpec spec;
#ifdef _WIN32
    spec.shellCommand = "echo linha1 && echo linha2";
#else
    spec.shellCommand = "echo linha1; echo linha2";
#endif
    std::vector<std::string> lines;
    auto r = taskforge::platform::run(spec, 20000, [&](const std::string& l) { lines.push_back(l); });
    CHECK(r.ok());
    CHECK(lines.size() >= 2 && lines[0].find("linha1") != std::string::npos);

    taskforge::platform::ProcessSpec slow;
#ifdef _WIN32
    slow.shellCommand = "ping -n 30 127.0.0.1 >nul";
#else
    slow.shellCommand = "sleep 30";
#endif
    auto t = taskforge::platform::run(slow, 600);
    CHECK(t.timedOut);
    CHECK(t.seconds < 10.0);
}

TEST(process_does_not_deadlock_on_large_output) {
    taskforge::platform::ProcessSpec spec;
#ifdef _WIN32
    spec.shellCommand = "for /L %i in (1,1,3000) do @echo 0123456789012345678901234567890123456789012345678901234567890123456789";
#else
    spec.shellCommand = "i=0; while [ $i -lt 3000 ]; do echo 0123456789012345678901234567890123456789012345678901234567890123456789; i=$((i+1)); done";
#endif
    auto r = taskforge::platform::run(spec, 60000);
    CHECK(r.ok());
    CHECK(r.output.size() > 200000);
}

TEST(host_driver_scrubs_secrets) {
    taskforge::platform::setUserEnv("ARESTRIX_TEST_API_KEY", "segredo-123");
    taskforge::sandbox::HostProcessDriver h;
    taskforge::sandbox::ExecutionParams p;
    p.useShell = true;
#ifdef _WIN32
    p.command = "echo [%ARESTRIX_TEST_API_KEY%]";
#else
    p.command = "echo [$ARESTRIX_TEST_API_KEY]";
#endif
    p.policy.timeoutSeconds = 20;
    auto res = h.execute(p);
    CHECK(res.stdoutOutput.find("segredo-123") == std::string::npos);
#ifdef _WIN32
    // limpa o valor persistido no Registro (HKCU\Environment)
    taskforge::platform::run(taskforge::platform::ProcessSpec{{"reg", "delete", "HKCU\\Environment", "/v", "ARESTRIX_TEST_API_KEY", "/f"}}, 10000);
#endif
}

// ---------------------------------------------------------------------------
// SVG
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Idioma do agente em runtime: skill + prompt definem o idioma do scaffolding
// ---------------------------------------------------------------------------
TEST(runtime_lang_detection_and_bilingual_tools) {
    using namespace taskforge::rt;

    // Detector: sinais fortes de cada lingua; vazio, sem sinais ou empate = Pt (padrao do projeto).
    CHECK(detectRuntimeLang("") == RuntimeLang::Pt);
    CHECK(detectRuntimeLang("Voce deve ler o arquivo e corrigir a tarefa conforme as instrucoes desta skill.") == RuntimeLang::Pt);
    CHECK(detectRuntimeLang("You must read the file and fix the task according to the instructions of this skill.") == RuntimeLang::En);
    CHECK(detectRuntimeLang(std::vector<std::string>{}) == RuntimeLang::Pt);
    CHECK(detectRuntimeLang(std::vector<std::string>{"", "You should read the file and write the output."}) == RuntimeLang::En);
    CHECK(detectRuntimeLang(std::vector<std::string>{"deve ler o arquivo", "the file and"}) == RuntimeLang::Pt);   // empate: Pt

    // Ferramentas built-in: descricoes no idioma do agente.
    auto ptTools = toolDefinitions({"read", "bash"}, RuntimeLang::Pt);
    CHECK(ptTools.size() == 2 && ptTools[0].description.rfind("Le um arquivo", 0) == 0);
    auto enTools = toolDefinitions({"read", "bash"}, RuntimeLang::En);
    CHECK(enTools.size() == 2 && enTools[0].description.rfind("Reads a text file", 0) == 0);

    // validate_svg: mensagens no idioma pedido.
    CHECK(!validateSvg("<svg><rect/></svg>", RuntimeLang::Pt).empty());
    CHECK(!validateSvg("<svg><rect/></svg>", RuntimeLang::En).empty());

    // Catalogo nativo por idioma (descricoes e esquemas localizados).
    const std::string httpId = std::string(taskforge::native::kIdPrefix) + "http";
    const auto* ptHttp = taskforge::native::findServer(httpId);
    CHECK(ptHttp && ptHttp->description.find("autorizou") != std::string::npos);
    bool enDesc = false;
    for (const auto& s : taskforge::native::serversForLang(RuntimeLang::En))
        if (s.id == httpId) enDesc = s.description.find("authorized") != std::string::npos;
    CHECK(enDesc);

    // Ferramenta nativa com contexto em ingles devolve o erro em ingles.
    taskforge::native::Context enCtx;
    enCtx.workspaceRoot = fs::current_path();
    enCtx.lang = RuntimeLang::En;
    auto r = taskforge::native::call(httpId, "http_get", json{{"url", "http://x"}}, enCtx);
    CHECK(r.isError && r.content.find("https") != std::string::npos);
    auto rf = taskforge::native::call(std::string(taskforge::native::kIdPrefix) + "arquivos", "read_file",
                                      json{{"path", "nao-existe-x.txt"}}, enCtx);
    CHECK(rf.isError && rf.content.find("File not found") != std::string::npos);
}

TEST(svg_validator) {
    using taskforge::rt::validateSvg;
    CHECK(validateSvg(R"(<svg viewBox="0 0 10 10" xmlns="http://www.w3.org/2000/svg"><rect id="a" width="5" height="5"><animate id="x" begin="0s" dur="1s" fill="freeze"/></rect><text>ok</text></svg>)").empty());
    CHECK(!validateSvg("<svg viewBox=\"0 0 1 1\"><g></svg>").empty());                       // tag desbalanceada
    CHECK(!validateSvg("<html></html>").empty());                                           // raiz errada
    CHECK(!validateSvg("<svg><rect/></svg>").empty());                                      // sem viewBox
    CHECK(!validateSvg("<svg viewBox=\"0 0 1 1\"><rect id=\"a\"/><rect id=\"a\"/></svg>").empty());   // id duplicado
    auto orphan = validateSvg("<svg viewBox=\"0 0 1 1\"><rect id=\"a\"><animate begin=\"nada.end + 1s\"/></rect></svg>");
    CHECK(!orphan.empty() && orphan[0].find("nada") != std::string::npos);
    auto shadow = validateSvg("<svg viewBox=\"0 0 1 1\"><defs><filter id=\"f\"><feDropShadow/></filter></defs><text filter=\"url(#f)\">x</text></svg>");
    bool typo = false;
    for (auto& s : shadow) if (s.find("TIPOGRAFIA") != std::string::npos) typo = true;
    CHECK(typo);
}

// ---------------------------------------------------------------------------
// Gerador de codigo
// ---------------------------------------------------------------------------
static taskforge::core::Graph tutorialGraph() {
    json defaults = {
        {"sandbox", {{"isolationLevel", "host_direct"}, {"network", "egress_llm_only"}, {"maxMemoryMB", 512}, {"timeoutSeconds", 120},
                     {"readOnlyMounts", json::array()}, {"readWriteMounts", json::array()}}},
        {"model", {{"provider", "deepseek"}, {"model", "deepseek-flash"}, {"skillPath", ""}, {"promptTemplate", ""}}},
        {"codeMode", {{"allowedTools", {"write", "read", "validate_svg"}}, {"customScripts", json::array()}}}};

    auto port = [](const char* id, const char* dir, const char* type, int branch = -1) {
        return json{{"id", id}, {"name", id}, {"direction", dir}, {"type", type}, {"dataType", ""}, {"conditionBranchIndex", branch}};
    };
    auto node = [&](const char* id, const char* label, const char* type, std::vector<json> outs, const char* body = "") {
        return json{{"id", id}, {"label", label}, {"type", type}, {"position", {{"x", 0}, {"y", 0}}},
                    {"inputs", json::array({port("in", "input", "flow")})}, {"outputs", json(outs)}, {"parameters", json::object()},
                    {"customLambdaBody", body}};
    };
    json gen = node("gen", "Agente_Gerador_DeepSeek", "agent", {port("out", "output", "flow")});
    gen["agentSettings"] = {{"inheritModel", false}, {"model", {{"skillPath", "skills/gerador.md"}}}, {"inheritSandbox", true}, {"inheritCodeMode", true}};
    json jev = node("jev", "Agente_Auditor_JEV", "agent", {port("out", "output", "flow")});
    jev["agentSettings"] = {{"inheritModel", false}, {"model", {{"provider", "jev"}, {"model", "jev-visual-evaluator"}, {"skillPath", "skills/jev.md"}}},
                            {"inheritSandbox", true}, {"inheritCodeMode", true}};
    json cond = node("cond", "Decisor_Qualidade", "condition", {port("b0", "output", "flow", 0), port("b1", "output", "flow", 1)},
                     "std::ifstream f(\"workspace/audit_decision.txt\"); std::string s; if (f.is_open()) std::getline(f, s);\n"
                     "return s.find(\"STATUS: APROVADO\") != std::string::npos ? 0 : 1;");

    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "SVG \"Agent\" Pipeline"}, {"description", "linha1\nlinha2"}, {"targetStandard", "C++20"},
                      {"compilerConfig", {{"compiler", "msvc"}, {"cppStandard", "C++20"}, {"buildSystem", "cmake"},
                                          {"taskflowIncludePath", "third_party/taskflow"}, {"outputBinaryName", "o"},
                                          {"enableOpenMP", false}, {"enableCuda", false}, {"extraFlags", json::array()}}},
                      {"version", "1"}, {"projectId", "tut"}, {"globalDefaults", defaults}}},
        {"nodes", json::array({gen,
                   node("a", "Linter", "static", {port("out", "output", "flow")}, "std::cout << \"A\\n\";"),
                   node("b", "Auditor", "static", {port("out", "output", "flow")}, "std::cout << \"B\\n\";"),
                   node("join", "Consolidador", "static", {port("out", "output", "flow")}),
                   jev, cond,
                   node("done", "Entrega", "static", {port("out", "output", "flow")})})},
        {"edges", json::array({
                   json{{"id", "e1"}, {"sourceNodeId", "gen"}, {"sourcePortId", "out"}, {"targetNodeId", "a"}, {"targetPortId", "in"}},
                   json{{"id", "e2"}, {"sourceNodeId", "gen"}, {"sourcePortId", "out"}, {"targetNodeId", "b"}, {"targetPortId", "in"}},
                   json{{"id", "e3"}, {"sourceNodeId", "a"}, {"sourcePortId", "out"}, {"targetNodeId", "join"}, {"targetPortId", "in"}},
                   json{{"id", "e4"}, {"sourceNodeId", "b"}, {"sourcePortId", "out"}, {"targetNodeId", "join"}, {"targetPortId", "in"}},
                   json{{"id", "e5"}, {"sourceNodeId", "join"}, {"sourcePortId", "out"}, {"targetNodeId", "jev"}, {"targetPortId", "in"}},
                   json{{"id", "e6"}, {"sourceNodeId", "jev"}, {"sourcePortId", "out"}, {"targetNodeId", "cond"}, {"targetPortId", "in"}},
                   json{{"id", "e7"}, {"sourceNodeId", "cond"}, {"sourcePortId", "b0"}, {"targetNodeId", "done"}, {"targetPortId", "in"}},
                   // SEM isFeedbackLoop: o gerador deve detectar o ciclo sozinho
                   json{{"id", "e8"}, {"sourceNodeId", "cond"}, {"sourcePortId", "b1"}, {"targetNodeId", "gen"}, {"targetPortId", "in"}}
                   })}};
    taskforge::core::Graph g;
    g.fromJson(schema);
    return g;
}

TEST(generator_tutorial_topology) {
    auto g = tutorialGraph();
    std::string src = taskforge::compiler::TaskflowGenerator::generateSource(g);

    CHECK(src.find("#include \"rt/Runtime.hpp\"") != std::string::npos);
    CHECK(src.find("#include <fstream>") != std::string::npos);                  // o tutorial usa std::ifstream
    CHECK(src.find("taskforge::rt::runAgent(\"gen\"") != std::string::npos);
    CHECK(src.find("taskforge::rt::runAgent(\"jev\"") != std::string::npos);
    CHECK(src.find("\"provider\":\"jev\"") != std::string::npos);                // modelo proprio do no auditor
    CHECK(src.find("\"provider\":\"deepseek\"") != std::string::npos);           // gerador herda o padrao global
    CHECK(src.find("\"skillPath\":\"skills/gerador.md\"") != std::string::npos);
    CHECK(src.find("\"isolationLevel\":\"host_direct\"") != std::string::npos);

    // fork / join
    CHECK(src.find("task_gen.precede(task_a)") != std::string::npos);
    CHECK(src.find("task_gen.precede(task_b)") != std::string::npos);
    CHECK(src.find("task_a.precede(task_join)") != std::string::npos);
    CHECK(src.find("task_b.precede(task_join)") != std::string::npos);
    // condicao: ramo 0 -> entrega, ramo 1 -> gerador (laco de retorno)
    CHECK(src.find("task_cond.precede(task_done, task_gen)") != std::string::npos);
    // o gerador e ponto de entrada (o laco nao conta como dependencia forte)
    CHECK(src.find("task_bootstrap.precede(task_gen)") != std::string::npos);
    CHECK(src.find("executor.run(taskflow).get()") != std::string::npos);
    // escapes: nome com aspas e quebra de linha na descricao nao quebram o codigo
    CHECK(src.find("SVG \\\"Agent\\\" Pipeline") != std::string::npos);
    CHECK(src.find("// Descricao: linha1 linha2") != std::string::npos);
}

TEST(generator_call_edges_are_not_flow) {
    using taskforge::compiler::TaskflowGenerator;
    auto base = tutorialGraph();
    json schema = base.toJson();

    auto port = [](const char* id, const char* dir, const char* type) {
        return json{{"id", id}, {"name", id}, {"direction", dir}, {"type", type},
                    {"dataType", ""}, {"conditionBranchIndex", -1}};
    };
    json specialist = {
        {"id", "specialist"}, {"label", "Specialist"}, {"type", "agent"},
        {"position", {{"x", 1200}, {"y", 400}}},
        {"inputs", json::array({port("specialist_in", "input", "flow")})},
        {"outputs", json::array({port("specialist_out", "output", "flow")})},
        {"parameters", json::object()},
        {"customLambdaBody", ""},
        {"agentSettings", {{"inheritModel", true}, {"inheritSandbox", true}, {"inheritCodeMode", true}}}
    };
    schema["nodes"].push_back(specialist);
    schema["edges"].push_back(json{
        {"id", "call1"}, {"sourceNodeId", "gen"}, {"sourcePortId", "out"},
        {"targetNodeId", "specialist"}, {"targetPortId", "specialist_in"},
        {"kind", "call"},
        {"callSettings", {{"maxCalls", 2}, {"timeoutSeconds", 30},
                          {"onError", "fail"}, {"description", "use specialist"}}}
    });

    taskforge::core::Graph g;
    g.fromJson(schema);
    std::string src = TaskflowGenerator::generateSource(g);

    CHECK(src.find("arx_callables") != std::string::npos);
    CHECK(src.find("arx_callers") != std::string::npos);
    CHECK(src.find("taskforge::rt::setCallRegistry(arx_callables, arx_callers)") != std::string::npos);
    CHECK(src.find("\"specialist\"") != std::string::npos);
    CHECK(src.find("\"label\":\"Specialist\"") != std::string::npos);
    CHECK(src.find("\"maxCalls\":2") != std::string::npos);
    CHECK(src.find("task_specialist") == std::string::npos);          // chamavel puro nao vira task
    CHECK(src.find("task_gen.precede(task_specialist)") == std::string::npos);
    CHECK(src.find("task_gen.precede(task_a)") != std::string::npos); // fluxo existente preservado

    // Chamada saindo de um no estatico deve falhar no gerador.
    auto& callEdge = schema["edges"][schema["edges"].size() - 1];
    callEdge["sourceNodeId"] = "a";
    taskforge::core::Graph bad;
    bad.fromJson(schema);
    bool threw = false;
    try {
        (void)TaskflowGenerator::generateSource(bad);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
}

TEST(call_registry_and_tool_definition) {
    using namespace taskforge::rt;
    setCallRegistry(
        R"({"specialist":{"kind":"agent","label":"Specialist","spec":{"provider":"deepseek","model":"x"}}})",
        R"({"caller":[{"target":"specialist","label":"Specialist","kind":"agent","maxCalls":2,"timeoutSeconds":10,"onError":"fail","description":"use specialist","notify":false}]})");

    auto targets = callTargetsFor("caller");
    CHECK(targets.size() == 1);
    CHECK(targets[0].id == "specialist");
    CHECK(targets[0].maxCalls == 2);
    CHECK(targets[0].description == "use specialist");
    CHECK(!targets[0].notify);
    CHECK(callTargetsFor("unknown").empty());

    auto defs = callToolDefinitions(targets, RuntimeLang::Pt);
    CHECK(defs.size() == 1);
    CHECK(defs[0].name == "call_agent");
    const std::string schema = defs[0].parameters.dump();
    CHECK(schema.find("\"specialist\"") != std::string::npos);

    // Alvo inexistente falha antes de qualquer chamada ao modelo.
    auto res = invokeCall("caller", "run", targets,
                          taskforge::Json{{"target", "missing"}, {"input", "x"}}, RuntimeLang::Pt);
    CHECK(res.isError);

    // Nao interfere em outros testes que usem runAgent.
    setCallRegistry("{}", "{}");
}

TEST(interaction_node_is_authored_and_compiles) {
    using taskforge::compiler::TaskflowGenerator;
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "Interaction"}, {"description", ""}, {"targetStandard", "C++20"},
                      {"version", "1"}, {"projectId", "test"}}},
        {"nodes", json::array({
            json{{"id", "ask"}, {"label", "Pergunta"}, {"type", "interaction"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array({json{{"id", "ask_in"}, {"name", "in"}, {"direction", "input"}, {"type", "flow"}}})},
                 {"outputs", json::array({json{{"id", "ask_out"}, {"name", "out"}, {"direction", "output"}, {"type", "flow"}}})},
                 {"parameters", json::object()},
                 {"customLambdaBody", ""},
                 {"interactionSettings", json{
                     {"mode", "form"}, {"schemaSource", "static"},
                     {"form", json{{"title", "Pergunta"}, {"fields", json::array({
                         json{{"id", "resposta"}, {"type", "text"}, {"label", "Resposta"}}
                     })}}},
                     {"channel", "any"}, {"wait", true}, {"timeoutSeconds", 300},
                     {"onTimeout", "fail"}, {"who", "any"}, {"sensitive", false}
                 }}}
        })},
        {"edges", json::array()}
    };

    taskforge::core::Graph graph;
    graph.fromJson(schema);
    const auto* ask = graph.getNode("ask");
    CHECK(ask != nullptr);
    CHECK(ask->type == taskforge::core::TaskflowNodeType::Interaction);
    CHECK(ask->interactionSettings.contains("form"));

    // O gerador emite a chamada ao runtime de interacao (canal headless na 2B1).
    std::string src = TaskflowGenerator::generateSource(graph);
    CHECK(src.find("taskforge::rt::runInteraction(\"ask\"") != std::string::npos);
}

TEST(interaction_generator_inherits_global_model) {
    using taskforge::compiler::TaskflowGenerator;
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {
            {"graphName", "GeneratedForm"}, {"description", ""}, {"targetStandard", "C++20"},
            {"version", "1"}, {"projectId", "test"},
            {"globalDefaults", {{"model", {{"provider", "deepseek"}, {"model", "deepseek-flash"}}}}}
        }},
        {"nodes", json::array({
            json{{"id", "ask"}, {"label", "Pergunta"}, {"type", "interaction"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array()}, {"outputs", json::array()},
                 {"parameters", json::object()}, {"customLambdaBody", ""},
                 {"interactionSettings", json{
                     {"schemaSource", "vertex"},
                     {"form", json{{"title", "Pergunta"}, {"fields", json::array()}}},
                     {"generator", json::object()},
                     {"channel", "any"}, {"onTimeout", "fail"}, {"timeoutSeconds", 300}
                 }}}
        })},
        {"edges", json::array()}
    };
    taskforge::core::Graph graph;
    graph.fromJson(schema);
    const auto* ask = graph.getNode("ask");
    CHECK(ask != nullptr);
    if (!ask) return;
    json spec = TaskflowGenerator::buildInteractionSpec(graph, *ask);
    CHECK(spec["generator"]["provider"] == "deepseek");
    CHECK(spec["generator"]["model"] == "deepseek-flash");
    CHECK(spec["generator"]["fallback"] == "fail");
}

TEST(subflow_callable_emits_native_function) {
    using taskforge::compiler::TaskflowGenerator;
    json childSchema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "Child"}, {"projectId", "test"}, {"targetStandard", "C++20"}}},
        {"nodes", json::array({
            json{{"id", "child_task"}, {"label", "ChildTask"}, {"type", "static"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array()}, {"outputs", json::array()},
                 {"parameters", json::object()}, {"customLambdaBody", "std::cout << \"child\\n\";"}}
        })},
        {"edges", json::array()}
    };
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "Parent"}, {"projectId", "test"}, {"targetStandard", "C++20"}}},
        {"nodes", json::array({
            json{{"id", "caller"}, {"label", "Caller"}, {"type", "agent"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array()},
                 {"outputs", json::array({json{{"id", "caller_out_call"}, {"name", "call"}, {"direction", "output"}, {"type", "call"}}})},
                 {"parameters", json::object()}, {"customLambdaBody", ""}},
            json{{"id", "child"}, {"label", "Child"}, {"type", "subflow"},
                 {"position", {{"x", 300}, {"y", 0}}},
                 {"inputs", json::array()}, {"outputs", json::array()},
                 {"parameters", json::object()}, {"customLambdaBody", ""},
                 {"childGraph", childSchema}}
        })},
        {"edges", json::array({
            json{{"id", "call_child"}, {"sourceNodeId", "caller"}, {"sourcePortId", "caller_out_call"},
                 {"targetNodeId", "child"}, {"targetPortId", "child_in"}, {"kind", "call"},
                 {"callSettings", {{"maxCalls", 1}, {"onError", "fail"}}}}
        })}
    };
    taskforge::core::Graph graph;
    graph.fromJson(schema);
    std::string parentSource = TaskflowGenerator::generateSource(graph);
    CHECK(parentSource.find("registerSubflow(\"child\"") != std::string::npos);
    CHECK(parentSource.find("arx_subflow_0_child_run") != std::string::npos);
    auto sources = TaskflowGenerator::generateSubflowSources(graph);
    CHECK(sources.count("subflows.cpp") == 1);
    if (sources.count("subflows.cpp")) {
        CHECK(sources["subflows.cpp"].find("namespace arx_subflow_0_child") != std::string::npos);
        CHECK(sources["subflows.cpp"].find("int arx_main(") != std::string::npos);
        CHECK(sources["subflows.cpp"].find("arx_subflow_0_child_run") != std::string::npos);
        CHECK(sources["subflows.cpp"].find("const std::string& arx_subflow_input") != std::string::npos);
        CHECK(sources["subflows.cpp"].find("&arx_subflow_input") != std::string::npos);
    }
}

TEST(nested_subflow_callable_emits_prefixed_functions) {
    using taskforge::compiler::TaskflowGenerator;
    json grandchildSchema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "Grandchild"}, {"projectId", "test"}, {"targetStandard", "C++20"}}},
        {"nodes", json::array({
            json{{"id", "grand_task"}, {"label", "GrandTask"}, {"type", "static"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array()}, {"outputs", json::array()},
                 {"parameters", json::object()}, {"customLambdaBody", "std::cout << \"grand\\n\";"}}
        })},
        {"edges", json::array()}
    };
    json childSchema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "Child"}, {"projectId", "test"}, {"targetStandard", "C++20"}}},
        {"nodes", json::array({
            json{{"id", "child_caller"}, {"label", "ChildCaller"}, {"type", "agent"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array()},
                 {"outputs", json::array({json{{"id", "child_out_call"}, {"name", "call"}, {"direction", "output"}, {"type", "call"}}})},
                 {"parameters", json::object()}, {"customLambdaBody", ""}},
            json{{"id", "grandchild"}, {"label", "GrandchildNode"}, {"type", "subflow"},
                 {"position", {{"x", 300}, {"y", 0}}},
                 {"inputs", json::array()}, {"outputs", json::array()},
                 {"parameters", json::object()}, {"customLambdaBody", ""},
                 {"childGraph", grandchildSchema}}
        })},
        {"edges", json::array({
            json{{"id", "child_call_grand"}, {"sourceNodeId", "child_caller"}, {"sourcePortId", "child_out_call"},
                 {"targetNodeId", "grandchild"}, {"targetPortId", "grandchild_in"}, {"kind", "call"},
                 {"callSettings", {{"maxCalls", 1}, {"onError", "fail"}}}}
        })}
    };
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "Parent"}, {"projectId", "test"}, {"targetStandard", "C++20"}}},
        {"nodes", json::array({
            json{{"id", "caller"}, {"label", "Caller"}, {"type", "agent"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array()},
                 {"outputs", json::array({json{{"id", "caller_out_call"}, {"name", "call"}, {"direction", "output"}, {"type", "call"}}})},
                 {"parameters", json::object()}, {"customLambdaBody", ""}},
            json{{"id", "child"}, {"label", "Child"}, {"type", "subflow"},
                 {"position", {{"x", 300}, {"y", 0}}},
                 {"inputs", json::array()}, {"outputs", json::array()},
                 {"parameters", json::object()}, {"customLambdaBody", ""},
                 {"childGraph", childSchema}}
        })},
        {"edges", json::array({
            json{{"id", "call_child"}, {"sourceNodeId", "caller"}, {"sourcePortId", "caller_out_call"},
                 {"targetNodeId", "child"}, {"targetPortId", "child_in"}, {"kind", "call"},
                 {"callSettings", {{"maxCalls", 1}, {"onError", "fail"}}}}
        })}
    };
    taskforge::core::Graph graph;
    graph.fromJson(schema);
    auto sources = TaskflowGenerator::generateSubflowSources(graph);
    CHECK(sources.count("subflows.cpp") == 1);
    if (sources.count("subflows.cpp")) {
        const std::string& code = sources["subflows.cpp"];
        CHECK(code.find("arx_subflow_0_child") != std::string::npos);
        CHECK(code.find("arx_subflow_n0_child_0_grandchild") != std::string::npos);
        CHECK(code.find("namespace arx_subflow_n0_child_0_grandchild") != std::string::npos);
    }
}

TEST(pipeline_subflow_emits_structured_outputs) {
    using taskforge::compiler::TaskflowGenerator;
    json childSchema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "PipelineChild"}, {"projectId", "test"}, {"targetStandard", "C++20"}}},
        {"nodes", json::array({
            json{{"id", "produce"}, {"label", "Produce"}, {"type", "static"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array()}, {"outputs", json::array()},
                 {"parameters", json::object()}, {"customLambdaBody", "std::cout << \"ok\\n\";"}},
            json{{"id", "deliver"}, {"label", "Relatorio"}, {"type", "output"},
                 {"position", {{"x", 300}, {"y", 0}}},
                 {"inputs", json::array()}, {"outputs", json::array()},
                 {"parameters", json::object()}, {"customLambdaBody", ""},
                 {"outputSettings", json{{"sourcePath", ".arestrix/out/produce.txt"}}}}
        })},
        {"edges", json::array()}
    };
    json pipelineInterface = {
        {"input", json{{"name", "Entrada"}}},
        {"outputs", json::array({json{{"name", "Relatorio"}, {"path", ".arestrix/out/produce.txt"}}})}
    };
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "Parent"}, {"projectId", "test"}, {"targetStandard", "C++20"}}},
        {"nodes", json::array({
            json{{"id", "caller"}, {"label", "Caller"}, {"type", "call"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array()},
                 {"outputs", json::array({json{{"id", "caller_out_call"}, {"name", "call"}, {"direction", "output"}, {"type", "call"}}})},
                 {"parameters", json::object()}, {"customLambdaBody", ""}},
            json{{"id", "child"}, {"label", "Child"}, {"type", "subflow"},
                 {"position", {{"x", 300}, {"y", 0}}},
                 {"inputs", json::array()}, {"outputs", json::array()},
                 {"parameters", json::object()}, {"customLambdaBody", ""},
                 {"childGraph", childSchema}, {"pipelineInterface", pipelineInterface}}
        })},
        {"edges", json::array({
            json{{"id", "call_child"}, {"sourceNodeId", "caller"}, {"sourcePortId", "caller_out_call"},
                 {"targetNodeId", "child"}, {"targetPortId", "child_in"}, {"kind", "call"},
                 {"callSettings", {{"maxCalls", 1}, {"onError", "fail"}}}}
        })}
    };
    taskforge::core::Graph graph;
    graph.fromJson(schema);
    auto sources = TaskflowGenerator::generateSubflowSources(graph);
    CHECK(sources.count("subflows.cpp") == 1);
    if (sources.count("subflows.cpp")) {
        const std::string& code = sources["subflows.cpp"];
        CHECK(code.find("arx_pipeline") != std::string::npos);
        CHECK(code.find("kind") != std::string::npos);
        CHECK(code.find("outputs") != std::string::npos);
        CHECK(code.find("Relatorio") != std::string::npos);
        CHECK(code.find("arx_outputs.push_back") != std::string::npos);
    }
}

TEST(call_vertex_compiles_flow_call) {
    using taskforge::compiler::TaskflowGenerator;
    auto port = [](const std::string& id, const std::string& dir, const std::string& type) {
        return json{{"id", id}, {"name", id}, {"direction", dir}, {"type", type}};
    };
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "CallVertex"}, {"projectId", "test"}, {"targetStandard", "C++20"}}},
        {"nodes", json::array({
            json{{"id", "prep"}, {"label", "Prep"}, {"type", "agent"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array({port("prep_in", "input", "flow")})},
                 {"outputs", json::array({port("prep_out", "output", "flow")})},
                 {"parameters", json::object()}, {"customLambdaBody", ""}},
            json{{"id", "invoke"}, {"label", "Invoke"}, {"type", "call"},
                 {"position", {{"x", 300}, {"y", 0}}},
                 {"inputs", json::array({port("invoke_in", "input", "flow")})},
                 {"outputs", json::array({port("invoke_out", "output", "flow"),
                                          port("invoke_call", "output", "call")})},
                 {"parameters", json::object()}, {"customLambdaBody", ""},
                 {"callSettings", {{"input", ""}, {"source", {{"kind", "previous"}}}}}},
            json{{"id", "target"}, {"label", "Target"}, {"type", "agent"},
                 {"position", {{"x", 600}, {"y", 0}}},
                 {"inputs", json::array({port("target_in", "input", "flow")})},
                 {"outputs", json::array({port("target_out", "output", "flow")})},
                 {"parameters", json::object()}, {"customLambdaBody", ""}}
        })},
        {"edges", json::array({
            json{{"id", "flow_prep_invoke"}, {"sourceNodeId", "prep"}, {"sourcePortId", "prep_out"},
                 {"targetNodeId", "invoke"}, {"targetPortId", "invoke_in"}, {"kind", "flow"}},
            json{{"id", "call_invoke_target"}, {"sourceNodeId", "invoke"}, {"sourcePortId", "invoke_call"},
                 {"targetNodeId", "target"}, {"targetPortId", "target_in"}, {"kind", "call"},
                 {"callSettings", {{"maxCalls", 1}, {"onError", "fail"}}}}
        })}
    };
    taskforge::core::Graph graph;
    graph.fromJson(schema);
    std::string src = TaskflowGenerator::generateSource(graph);
    CHECK(src.find("taskforge::rt::runFlowCall(\"invoke\"") != std::string::npos);
    CHECK(src.find("task_invoke") != std::string::npos);
    CHECK(src.find("task_prep.precede(task_invoke)") != std::string::npos);
    CHECK(src.find("task_target") == std::string::npos);
    CHECK(src.find("\"invoke\"") != std::string::npos);
    CHECK(src.find("\"from\":[\"prep\"]") != std::string::npos);

    // Sem a aresta de chamada, o vertice Call e invalido.
    schema["edges"] = json::array({schema["edges"][0]});
    taskforge::core::Graph bad;
    bad.fromJson(schema);
    bool threw = false;
    try {
        (void)TaskflowGenerator::generateSource(bad);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
}

TEST(trace_records_tasks_and_calls_without_payloads) {
    using namespace taskforge::rt;
    const fs::path oldCwd = fs::current_path();
    const fs::path dir = makeTempDir("trace-run");
    const std::string oldRunId = taskforge::platform::getEnv("ARESTRIX_RUN_ID");
    taskforge::platform::setProcessEnv("ARESTRIX_RUN_ID", "run-test-trace");
    fs::current_path(dir);

    traceTaskStart("flow", "Flow");
    traceTaskEnd("flow", "ok");
    traceCallStart("flow/target#1", "flow", "target", "Target", "agent", 1);
    traceTaskStart("target", "Target");
    traceTaskEnd("target", "ok");
    traceCallEnd("flow/target#1", "ok");
    finishTrace(true);

    const fs::path file = dir / ".arestrix" / "runs" / "run-test-trace" / "trace.json";
    CHECK(fs::is_regular_file(file));
    std::ifstream in(file);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    CHECK(content.find("\"runId\":\"run-test-trace\"") != std::string::npos ||
          content.find("\"runId\": \"run-test-trace\"") != std::string::npos);
    CHECK(content.find("\"status\":\"success\"") != std::string::npos ||
          content.find("\"status\": \"success\"") != std::string::npos);
    CHECK(content.find("\"nodeId\":\"flow\"") != std::string::npos);
    CHECK(content.find("\"callId\":\"flow/target#1\"") != std::string::npos);
    CHECK(content.find("\"targetId\":\"target\"") != std::string::npos);
    CHECK(content.find("\"parentCallId\":\"flow/target#1\"") != std::string::npos);

    fs::current_path(oldCwd);
    taskforge::platform::setProcessEnv("ARESTRIX_RUN_ID", oldRunId);
    fs::remove_all(dir);
}

TEST(async_call_returns_pending_then_result_via_call_result) {
    using namespace taskforge::rt;
    const std::string oldNotifications = taskforge::platform::getEnv("ARESTRIX_NOTIFICATIONS");
    taskforge::platform::setProcessEnv("ARESTRIX_NOTIFICATIONS", "0");

    setCallRegistry(
        R"({"slow":{"kind":"subflow","label":"Slow"}})",
        R"({"caller":[{"target":"slow","label":"Slow","kind":"subflow","maxCalls":1,"allowAsync":true}]})");
    registerSubflow("slow", [](const std::string& input) {
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        return "eco:" + input;
    });

    auto targets = callTargetsFor("caller");
    auto defs = asyncCallToolDefinitions(targets, RuntimeLang::Pt);
    CHECK(defs.size() == 1);
    CHECK(defs[0].name == "call_result");
    auto callDefs = callToolDefinitions(targets, RuntimeLang::Pt);
    CHECK(!callDefs.empty());
    CHECK(callDefs[0].parameters.dump().find("\"async\"") != std::string::npos);

    auto pending = invokeCallAsync("caller", "run", targets,
                                   taskforge::Json{{"target", "slow"}, {"input", "x"}, {"async", true}},
                                   RuntimeLang::Pt);
    CHECK(!pending.isError);
    auto p = taskforge::jsonutil::parse(pending.content);
    const std::string callId = p.value("callId", std::string());
    CHECK(!callId.empty());
    CHECK(p.value("status", std::string()) == "pending");

    auto early = fetchAsyncCallResult("caller", "run", taskforge::Json{{"callId", callId}}, RuntimeLang::Pt);
    CHECK(!early.isError);
    const std::string earlyText = early.content;
    CHECK(earlyText.find("\"status\":\"pending\"") != std::string::npos ||
          earlyText.find("\"status\": \"pending\"") != std::string::npos ||
          earlyText.find("eco:x") != std::string::npos);

    drainAsyncCalls();
    auto done = fetchAsyncCallResult("caller", "run", taskforge::Json{{"callId", callId}}, RuntimeLang::Pt);
    CHECK(!done.isError);
    CHECK(done.content.find("eco:x") != std::string::npos);
    CHECK(done.content.find(callId) != std::string::npos);

    auto wrong = fetchAsyncCallResult("other", "run", taskforge::Json{{"callId", callId}}, RuntimeLang::Pt);
    CHECK(wrong.isError);

    const std::string oldAsync = taskforge::platform::getEnv("ARESTRIX_ASYNC_CALLS");
    taskforge::platform::setProcessEnv("ARESTRIX_ASYNC_CALLS", "0");
    auto disabled = invokeCallAsync("caller", "run", targets,
                                    taskforge::Json{{"target", "slow"}, {"input", "x"}, {"async", true}},
                                    RuntimeLang::Pt);
    CHECK(disabled.isError);
    taskforge::platform::setProcessEnv("ARESTRIX_ASYNC_CALLS", oldAsync);

    setCallRegistry("{}", "{}");
    taskforge::platform::setProcessEnv("ARESTRIX_NOTIFICATIONS", oldNotifications);
}

TEST(notification_channel_writes_jsonl_and_respects_opt_out) {
    using namespace taskforge::rt;
    const fs::path oldCwd = fs::current_path();
    const fs::path dir = makeTempDir("notification-run");
    const std::string oldRunId = taskforge::platform::getEnv("ARESTRIX_RUN_ID");
    const std::string oldEnabled = taskforge::platform::getEnv("ARESTRIX_NOTIFICATIONS");
    taskforge::platform::setProcessEnv("ARESTRIX_RUN_ID", "run-test-notify");
    taskforge::platform::setProcessEnv("ARESTRIX_NOTIFICATIONS", "1");
    fs::current_path(dir);

    notify("caller", "call.completed", "success", "Chamada concluída", "caller -> specialist",
           taskforge::Json{{"target", "specialist"}, {"kind", "agent"}});

    const fs::path file = dir / ".arestrix" / "runs" / "run-test-notify" / "notifications.jsonl";
    CHECK(fs::is_regular_file(file));
    std::ifstream in(file);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    CHECK(content.find("\"kind\":\"call.completed\"") != std::string::npos ||
          content.find("\"kind\": \"call.completed\"") != std::string::npos);
    CHECK(content.find("specialist") != std::string::npos);
    CHECK(content.find("\"severity\":\"success\"") != std::string::npos ||
          content.find("\"severity\": \"success\"") != std::string::npos);

    if (fs::is_regular_file(file)) {
        const auto before = fs::file_size(file);
        taskforge::platform::setProcessEnv("ARESTRIX_NOTIFICATIONS", "0");
        notify("caller", "call.failed", "error", "Chamada falhou", "nao deve gravar");
        CHECK(fs::file_size(file) == before);
    } else {
        CHECK(false);
    }

    fs::current_path(oldCwd);
    taskforge::platform::setProcessEnv("ARESTRIX_RUN_ID", oldRunId);
    taskforge::platform::setProcessEnv("ARESTRIX_NOTIFICATIONS", oldEnabled);
    fs::remove_all(dir);
}

TEST(interaction_runtime_reads_answers_file) {
    using namespace taskforge::rt;
    const fs::path oldCwd = fs::current_path();
    const fs::path dir = makeTempDir("interaction-run");
    const fs::path answers = dir / "answers.json";
    {
        std::ofstream out(answers);
        out << R"({"ask":{"tipo":"pj","obs":"ok"},"blank":{"tipo":"   "}})";
    }

    const std::string oldEnv = taskforge::platform::getEnv("ARESTRIX_INTERACTION_ANSWERS");
    taskforge::platform::setProcessEnv("ARESTRIX_INTERACTION_ANSWERS", answers.string());
    const std::string oldRunId = taskforge::platform::getEnv("ARESTRIX_RUN_ID");
    taskforge::platform::setProcessEnv("ARESTRIX_RUN_ID", "run-test-audit");
    fs::current_path(dir);

    const std::string spec = R"({
        "mode":"form","schemaSource":"static",
        "form":{"title":"Pergunta","fields":[
            {"id":"tipo","type":"choice","label":"Tipo","required":true,"options":[{"value":"pf"},{"value":"pj"}]},
            {"id":"obs","type":"text","label":"Observacao","required":false}
        ]},
        "channel":"any","timeoutSeconds":300,"onTimeout":"fail","sensitive":false
    })";

    std::string result = runInteraction("ask", "Pergunta", spec);
    CHECK(result.find("\"tipo\":\"pj\"") != std::string::npos);
    CHECK(fs::is_regular_file(dir / ".arestrix" / "out" / "ask.txt"));
    CHECK(fs::is_regular_file(dir / ".arestrix" / "out" / "ask.json"));

    std::ifstream txt(dir / ".arestrix" / "out" / "ask.txt");
    std::string content((std::istreambuf_iterator<char>(txt)), std::istreambuf_iterator<char>());
    txt.close();
    CHECK(content.find("Tipo: pj") != std::string::npos);
    CHECK(fs::is_directory(dir / ".arestrix" / "runs" / "run-test-audit" / "interactions"));
    int auditFiles = 0;
    for (const auto& entry : fs::recursive_directory_iterator(dir / ".arestrix" / "runs")) {
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
            ++auditFiles;
            std::ifstream audit(entry.path());
            std::string auditText((std::istreambuf_iterator<char>(audit)), std::istreambuf_iterator<char>());
            CHECK(auditText.find("\"status\": \"ok\"") != std::string::npos);
            CHECK(auditText.find("\"channel\": \"answers\"") != std::string::npos);
            CHECK(auditText.find("tipo") != std::string::npos);
        }
    }
    CHECK(auditFiles >= 1);

    // Sem resposta para o no, o canal falha fechado.
    bool threw = false;
    try {
        (void)runInteraction("ask2", "Sem respostas", spec);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);

    // Campo obrigatório em branco também falha fechado.
    bool blankThrew = false;
    try {
        (void)runInteraction("blank", "Em branco", spec);
    } catch (const std::exception&) {
        blankThrew = true;
    }
    CHECK(blankThrew);

    fs::current_path(oldCwd);
    taskforge::platform::setProcessEnv("ARESTRIX_INTERACTION_ANSWERS", oldEnv);
    taskforge::platform::setProcessEnv("ARESTRIX_RUN_ID", oldRunId);
    fs::remove_all(dir);
}

TEST(interaction_runtime_via_call_agent) {
    using namespace taskforge::rt;
    const fs::path oldCwd = fs::current_path();
    const fs::path dir = makeTempDir("interaction-call");
    const fs::path answers = dir / "answers.json";
    {
        std::ofstream out(answers);
        out << R"({"ask":{"tipo":"pj"}})";
    }

    const std::string oldEnv = taskforge::platform::getEnv("ARESTRIX_INTERACTION_ANSWERS");
    taskforge::platform::setProcessEnv("ARESTRIX_INTERACTION_ANSWERS", answers.string());
    fs::current_path(dir);

    setCallRegistry(
        R"({"ask":{"kind":"interaction","label":"Pergunta","spec":{"schemaSource":"static","form":{"title":"Pergunta","fields":[{"id":"tipo","type":"choice","label":"Tipo","required":true,"options":[{"value":"pf"},{"value":"pj"}]}]},"onTimeout":"fail"}}})",
        R"({"caller":[{"target":"ask","label":"Pergunta","kind":"interaction","maxCalls":1,"onError":"fail","description":"ask"}]})");

    auto targets = callTargetsFor("caller");
    auto res = invokeCall("caller", "run", targets,
                          taskforge::Json{{"target", "ask"}, {"input", "oi"}}, RuntimeLang::Pt);
    CHECK(!res.isError);
    CHECK(res.content.find("\"answers\"") != std::string::npos);
    CHECK(res.content.find("\"tipo\":\"pj\"") != std::string::npos);

    setCallRegistry("{}", "{}");
    fs::current_path(oldCwd);
    taskforge::platform::setProcessEnv("ARESTRIX_INTERACTION_ANSWERS", oldEnv);
    fs::remove_all(dir);
}

TEST(interaction_host_protocol_roundtrip) {
    const fs::path dir = makeTempDir("interaction-host");
    taskforge::platform::ProcessSpec spec;
    spec.argv = {taskforge::platform::executablePath().string(), "--interaction-host-child"};
    spec.workingDir = dir;
    spec.captureStdin = true;
    spec.env["ARESTRIX_INTERACTION_HOST"] = "1";
    spec.env["ARESTRIX_INTERACTION_ANSWERS"] = "";

    std::string error;
    auto proc = taskforge::platform::Process::start(spec, error);
    CHECK(proc != nullptr);
    if (!proc) {
        fs::remove_all(dir);
        return;
    }

    std::string pending;
    bool gotRequest = false;
    bool sentAnswer = false;
    int code = -1;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (std::chrono::steady_clock::now() < deadline) {
        std::string chunk;
        auto status = proc->read(chunk, 100);
        if (!chunk.empty()) {
            pending += chunk;
            size_t pos;
            while ((pos = pending.find('\n')) != std::string::npos) {
                std::string line = pending.substr(0, pos);
                pending.erase(0, pos + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                const std::string prefix = "[ARX_INTERACTION] ";
                if (line.rfind(prefix, 0) == 0) {
                    auto request = taskforge::jsonutil::tryParse(line.substr(prefix.size()));
                    CHECK(request && request->is_object());
                    if (request && request->is_object()) {
                        CHECK(request->value("nodeId", std::string()) == "ask");
                        CHECK(request->value("timeoutSeconds", 0) == 5);
                        CHECK(request->contains("form"));
                        json answer{{"requestId", request->value("requestId", std::string())},
                                    {"answers", json{{"tipo", "pj"}, {"obs", "host"}}}};
                        sentAnswer = proc->writeStdin("[ARX_ANSWER] " + answer.dump() + "\n");
                        if (sentAnswer) proc->closeStdin();
                        gotRequest = true;
                    }
                } else if (!line.empty()) {
                    // Diagnóstico: erros/saídas do processo filho chegam pelo mesmo pipe.
                    std::cout << "  [host child] " << line << std::endl;
                }
            }
        }
        if (status == taskforge::platform::ReadStatus::Eof) break;
    }

    proc->wait(5000, code);
    CHECK(gotRequest);
    CHECK(sentAnswer);
    std::cout << "  host child exit code: " << code << std::endl;
    CHECK(code == 0);
    CHECK(fs::is_regular_file(dir / ".arestrix" / "out" / "ask.txt"));
    fs::remove_all(dir);
}

TEST(interaction_host_timeout_fails_closed) {
    const fs::path dir = makeTempDir("interaction-host-timeout");
    taskforge::platform::ProcessSpec spec;
    spec.argv = {taskforge::platform::executablePath().string(), "--interaction-host-child-timeout"};
    spec.workingDir = dir;
    spec.captureStdin = true;
    spec.env["ARESTRIX_INTERACTION_HOST"] = "1";
    spec.env["ARESTRIX_INTERACTION_ANSWERS"] = "";

    std::string error;
    auto proc = taskforge::platform::Process::start(spec, error);
    CHECK(proc != nullptr);
    if (!proc) {
        fs::remove_all(dir);
        return;
    }

    std::string output;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
    while (std::chrono::steady_clock::now() < deadline) {
        std::string chunk;
        auto status = proc->read(chunk, 100);
        output += chunk;
        if (status == taskforge::platform::ReadStatus::Eof) break;
    }
    int code = -1;
    proc->wait(5000, code);
    CHECK(code != 0);
    CHECK(output.find("tempo esgotado") != std::string::npos);
    fs::remove_all(dir);
}

TEST(generator_interaction_as_callable) {
    using taskforge::compiler::TaskflowGenerator;
    auto port = [](const char* id, const char* dir, const char* type) {
        return json{{"id", id}, {"name", id}, {"direction", dir}, {"type", type},
                    {"dataType", ""}, {"conditionBranchIndex", -1}};
    };
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "InteractionCall"}, {"description", ""}, {"targetStandard", "C++20"},
                      {"version", "1"}, {"projectId", "test"}}},
        {"nodes", json::array({
            json{{"id", "caller"}, {"label", "Caller"}, {"type", "agent"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array({port("caller_in", "input", "flow")})},
                 {"outputs", json::array({port("caller_out", "output", "flow")})},
                 {"parameters", json::object()}, {"customLambdaBody", ""}},
            json{{"id", "ask"}, {"label", "Pergunta"}, {"type", "interaction"},
                 {"position", {{"x", 300}, {"y", 0}}},
                 {"inputs", json::array({port("ask_in", "input", "flow")})},
                 {"outputs", json::array({port("ask_out", "output", "flow")})},
                 {"parameters", json::object()}, {"customLambdaBody", ""},
                 {"interactionSettings", json{
                     {"schemaSource", "static"},
                     {"form", json{{"title", "Pergunta"}, {"fields", json::array({
                         json{{"id", "tipo"}, {"type", "choice"}, {"label", "Tipo"}, {"options", json::array({
                             json{{"value", "pf"}}, json{{"value", "pj"}}
                         })}}
                     })}}},
                     {"channel", "any"}, {"onTimeout", "fail"}
                 }}}
        })},
        {"edges", json::array({
            json{{"id", "call_ask"}, {"sourceNodeId", "caller"}, {"sourcePortId", "caller_out"},
                 {"targetNodeId", "ask"}, {"targetPortId", "ask_in"}, {"kind", "call"},
                 {"callSettings", {{"maxCalls", 1}, {"onError", "fail"}, {"description", "ask"}}}}
        })}
    };

    taskforge::core::Graph graph;
    graph.fromJson(schema);
    std::string src = TaskflowGenerator::generateSource(graph);
    CHECK(src.find("taskforge::rt::setCallRegistry(arx_callables, arx_callers)") != std::string::npos);
    CHECK(src.find("\"kind\":\"interaction\"") != std::string::npos);
    CHECK(src.find("task_ask") == std::string::npos);   // chamavel puro nao vira task de fluxo
}

TEST(generator_critical_sections_use_key_and_concurrency) {
    auto base = tutorialGraph();
    json schema = base.toJson();
    for (auto& node : schema["nodes"]) {
        if (node["id"] == "a") {
            node["type"] = "critical";
            node["criticalSectionId"] = "alpha";
            node["parameters"] = json{{"maxConcurrency", 2}};
        } else if (node["id"] == "b") {
            node["type"] = "critical";
            node["criticalSectionId"] = "beta";
            node["parameters"] = json{{"maxConcurrency", 3}};
        }
    }

    taskforge::core::Graph g;
    g.fromJson(schema);
    const std::string src = taskforge::compiler::TaskflowGenerator::generateSource(g);

    // Uma secao por chave, com a concorrencia vinda de parameters.maxConcurrency.
    CHECK(src.find("tf::Semaphore critical_sec_alpha_0(2);") != std::string::npos);
    CHECK(src.find("tf::Semaphore critical_sec_beta_1(3);") != std::string::npos);
    CHECK(src.find("task_a.acquire(critical_sec_alpha_0);") != std::string::npos);
    CHECK(src.find("task_a.release(critical_sec_alpha_0);") != std::string::npos);
    CHECK(src.find("task_b.acquire(critical_sec_beta_1);") != std::string::npos);
    CHECK(src.find("task_b.release(critical_sec_beta_1);") != std::string::npos);
    // O semaforo global antigo nao existe mais.
    CHECK(src.find("critical_sec(1)") == std::string::npos);
}

TEST(generator_condition_with_gap_uses_noop) {
    auto g = tutorialGraph();
    // remove o ramo 0 (entrega): o ramo 1 deve continuar sendo o indice 1
    g.removeEdge("e7");
    std::string src = taskforge::compiler::TaskflowGenerator::generateSource(g);
    auto pos = src.find("task_cond.precede(branch_noop_0, task_gen)");
    CHECK(pos != std::string::npos);
}

TEST(generator_switch_selects_case_with_default_fallback) {
    auto base = tutorialGraph();
    json schema = base.toJson();
    json& nodes = schema["nodes"];
    bool found = false;
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i]["id"] != "cond") continue;
        nodes[i]["type"] = "switch";
        nodes[i]["outputs"].push_back(json{{"id", "b2"}, {"name", "default"}, {"direction", "output"}, {"type", "flow"},
                                           {"dataType", ""}, {"conditionBranchIndex", 2}});
        found = true;
    }
    CHECK(found);
    taskforge::core::Graph g;
    g.fromJson(schema);
    std::string src = taskforge::compiler::TaskflowGenerator::generateSource(g);

    CHECK(src.find("auto arx_select = [&]() -> int {") != std::string::npos);        // o corpo do usuario vira o seletor
    CHECK(src.find("const int arx_cases = 3;") != std::string::npos);                // 2 casos + default
    CHECK(src.find("arx_case = arx_cases - 1;") != std::string::npos);               // fora do intervalo -> default
    CHECK(src.find("audit_decision.txt") != std::string::npos);                      // corpo preservado
    CHECK(src.find("task_cond.precede(task_done, task_gen)") != std::string::npos);  // casos 0 e 1 como no condition
    CHECK(src.find("task_bootstrap.precede(task_gen)") != std::string::npos);        // o retorno ainda e laco, nao entrada dupla

    // sem corpo: o seletor cai direto no default
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i]["id"] == "cond") nodes[i]["customLambdaBody"] = "";
    taskforge::core::Graph g2;
    g2.fromJson(schema);
    std::string src2 = taskforge::compiler::TaskflowGenerator::generateSource(g2);
    CHECK(src2.find("return 2;") != std::string::npos);

    // o tipo "switch" faz roundtrip no JSON
    CHECK(g.toJson()["nodes"].dump().find("\"type\":\"switch\"") != std::string::npos);
}

TEST(generator_is_deterministic) {
    auto g = tutorialGraph();
    CHECK(taskforge::compiler::TaskflowGenerator::generateSource(g) == taskforge::compiler::TaskflowGenerator::generateSource(g));
}

TEST(generator_cpp_string_escapes) {
    using taskforge::compiler::TaskflowGenerator;
    CHECK(TaskflowGenerator::cppString("a\"b") == "\"a\\\"b\"");
    CHECK(TaskflowGenerator::cppString("a\\b") == "\"a\\\\b\"");
    CHECK(TaskflowGenerator::cppString("x\ny") == "\"x\\ny\"");
    CHECK(TaskflowGenerator::cppString("??=") == "\"\\?\\?=\"");
}

TEST(generator_output_vertex_copies_artifact_with_non_empty_body) {
    using taskforge::compiler::TaskflowGenerator;
    auto port = [](const char* id, const char* name, const char* dir, const char* type) {
        return json{{"id", id}, {"name", name}, {"direction", dir}, {"type", type}};
    };
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "output"}, {"description", ""}, {"targetStandard", "C++20"},
                      {"compilerConfig", {{"compiler", "msvc"}, {"cppStandard", "C++20"}, {"buildSystem", "cmake"},
                                          {"taskflowIncludePath", "third_party/taskflow"}, {"outputBinaryName", "o"},
                                          {"enableOpenMP", false}, {"enableCuda", false}, {"extraFlags", json::array()}}},
                      {"version", "1"}, {"projectId", "output"}}},
        {"nodes", json::array({
            json{{"id", "origem"}, {"label", "Origem"}, {"type", "static"}, {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array()}, {"outputs", json::array({port("origem_out", "out", "output", "flow")})},
                 {"parameters", json::object()}, {"customLambdaBody", ""}},
            json{{"id", "entrega"}, {"label", "Entrega"}, {"type", "output"}, {"position", {{"x", 300}, {"y", 0}}},
                 {"inputs", json::array({port("entrega_in", "in", "input", "flow"),
                                        port("entrega_data", "data_in", "input", "data")})},
                 {"outputs", json::array({port("entrega_out", "out", "output", "flow")})},
                 {"parameters", json::object()},
                 // corpo padrao de um vertice criado na interface: nao copia por conta propria
                 {"customLambdaBody", "std::cout << \"corpo do usuario\\n\";"},
                 {"outputSettings", {{"sourcePath", "workspace/a.md"}, {"destinationPath", "exports/a.md"},
                                     {"artifactType", "markdown"}, {"displayName", "A"}}}}
                 })},
        {"edges", json::array({json{{"id", "e1"}, {"sourceNodeId", "origem"}, {"sourcePortId", "origem_out"},
                                    {"targetNodeId", "entrega"}, {"targetPortId", "entrega_in"}}})}};
    taskforge::core::Graph g;
    g.fromJson(schema);
    std::string src = TaskflowGenerator::generateSource(g);

    CHECK(src.find("std::string arx_out_src = \"workspace/a.md\";") != std::string::npos);
    CHECK(src.find("std::string arx_out_dst = \"exports/a.md\";") != std::string::npos);
    CHECK(src.find("std::filesystem::copy_file(arx_out_src, arx_out_dst") != std::string::npos);
    CHECK(src.find("if (!arx_out_parent.empty()) std::filesystem::create_directories(arx_out_parent);") != std::string::npos);
    CHECK(src.find("corpo do usuario") != std::string::npos);            // corpo do usuario preservado
    CHECK(src.find("[OUTPUT_DELIVERY]") != std::string::npos);           // registrado uma vez para a interface
}

TEST(generator_injects_memory_context_for_enabled_agent) {
    using taskforge::compiler::TaskflowGenerator;
    auto port = [](const char* id, const char* name, const char* dir, const char* type) {
        return json{{"id", id}, {"name", name}, {"direction", dir}, {"type", type}};
    };
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "memory"}, {"description", ""}, {"targetStandard", "C++20"},
                      {"compilerConfig", {{"compiler", "msvc"}, {"cppStandard", "C++20"}, {"buildSystem", "cmake"},
                                          {"taskflowIncludePath", "third_party/taskflow"}, {"outputBinaryName", "m"},
                                          {"enableOpenMP", false}, {"enableCuda", false}, {"extraFlags", json::array()}}},
                      {"version", "1"}, {"projectId", "proj-memoria"},
                       {"globalDefaults", {{"memory", {{"embeddingEnabled", true},
                                                       {"embeddingModel", "test/multilingual-embed"},
                                                       {"embeddingBaseUrl", "http://127.0.0.1:9999/v1"},
                                                       {"embeddingBatchSize", 8},
                                                       {"embeddingRevision", "rev-1"},
                                                       {"embeddingTruncateDim", 768},
                                                       {"validatedReinforcement", true},
                                                       {"promptCache", true},
                                                       {"consolidationMode", "idle"},
                                                       {"consolidationIdleSeconds", 60},
                                                       {"consolidationDormantDays", 90}}}}}}},
        {"nodes", json::array({
            json{{"id", "origem"}, {"label", "Origem"}, {"type", "static"}, {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array()}, {"outputs", json::array({port("origem_out", "out", "output", "flow")})},
                 {"parameters", json::object()}, {"customLambdaBody", ""}},
            json{{"id", "agente"}, {"label", "Agente"}, {"type", "agent"}, {"position", {{"x", 300}, {"y", 0}}},
                 {"inputs", json::array({port("agente_in", "in", "input", "flow")})},
                 {"outputs", json::array({port("agente_out", "out", "output", "flow")})},
                 {"parameters", json::object()}, {"customLambdaBody", ""},
                 {"validationRules", json::array({json{{"targetPathPattern", "artefatos/{itemId}.md"},
                                                       {"minSizeBytes", 400},
                                                       {"contentPattern", "STATUS_OK"}}})},
                 {"agentSettings", {{"inheritMemory", false},
                                    {"memory", {{"enabled", true}, {"persistent", true},
                                                {"readBlackboard", true}, {"writeBlackboard", true},
                                                {"semanticLessons", true}, {"recordLessons", true},
                                                {"allowedKeys", json::array({"resumo"})},
                                                {"writeKeys", json::array({"resumo", "last_stage"})},
                                                {"maxLessonsPerRun", 5}, {"maxLessonChars", 1234},
                                                {"sources", {{"enabled", true},
                                                            {"paths", json::array({"docs"})},
                                                            {"maxFileBytes", 4096},
                                                            {"maxFiles", 7}}},
                                                {"domains", json::array({"svg_typography"})}}}}}}
                 })},
        {"edges", json::array({json{{"id", "e1"}, {"sourceNodeId", "origem"}, {"sourcePortId", "origem_out"},
                                    {"targetNodeId", "agente"}, {"targetPortId", "agente_in"}}})}};
    taskforge::core::Graph g;
    g.fromJson(schema);
    std::string src = TaskflowGenerator::generateSource(g);

    CHECK(src.find("#include \"memory/MemoryService.hpp\"") != std::string::npos);
    CHECK(src.find("memory.configure(projectId, arx_mem_persistent, arx_mem_persistent ? arx_mem_db : std::string(), arx_mem_readonly)") != std::string::npos);
    CHECK(src.find("memory.configureEmbeddings(projectId, arx_embedding_config)") != std::string::npos);
    CHECK(src.find("memory.configureUtility(projectId, taskforge::Json::parse(") != std::string::npos);
    CHECK(src.find("memory.configureMaintenance(projectId, taskforge::memory::maintenanceConfigFromJson("
                   "taskforge::Json::parse(") != std::string::npos);
    CHECK(src.find("\"consolidationMode\":\"idle\"") != std::string::npos);
    CHECK(src.find("\"consolidationIdleSeconds\":60") != std::string::npos);
    CHECK(src.find("\"consolidationDormantDays\":90") != std::string::npos);
    CHECK(src.find("arx_embedding_config.enabled = true;") != std::string::npos);
    CHECK(src.find("arx_embedding_config.model = \"test/multilingual-embed\";") != std::string::npos);
    CHECK(src.find("arx_embedding_config.baseUrl = \"http://127.0.0.1:9999/v1\";") != std::string::npos);
    CHECK(src.find("arx_embedding_config.batchSize = 8;") != std::string::npos);
    CHECK(src.find("arx_embedding_config.revision = \"rev-1\";") != std::string::npos);
    CHECK(src.find("arx_embedding_config.truncateDim = 768;") != std::string::npos);
    CHECK(src.find("ARESTRIX_PROJECT_ROOT") != std::string::npos);
    CHECK(src.find("ARESTRIX_MEMORY_DB") != std::string::npos);
    CHECK(src.find("ARESTRIX_TELEMETRY_DB") != std::string::npos);
    CHECK(src.find("memory.configureTelemetry(projectId, arx_telemetry_db)") != std::string::npos);
    CHECK(src.find("taskforge::rt::currentItemId(\"pipeline\")") != std::string::npos);
    // Regressao 2.5.0: buildBrief usa arx_item_id; sem a captura o codigo gerado nao compila.
    CHECK(src.find("[&ctx, &memory, &projectId, &arx_item_id]") != std::string::npos);
    CHECK(src.find("memory.buildBrief(projectId, arx_item_id, std::vector<std::string>{\"svg_typography\"}, "
                   "std::vector<std::string>{}, 800, true, false, &arx_brief_info, \"agente\", \"\", "
                   "taskforge::rt::currentRunId(\"agente\"), \"agente\")") != std::string::npos);
    // E1: as regras de artefato chegam ao codigo gerado e o veredito e ligado
    // ao episodio depois de runAgent.
    CHECK(src.find("#include \"rt/ArtifactValidation.hpp\"") != std::string::npos);
    CHECK(src.find("taskforge::rt::validateArtifacts(taskforge::Json::parse(") != std::string::npos);
    CHECK(src.find("\"targetPathPattern\":\"artefatos/{itemId}.md\"") != std::string::npos);
    CHECK(src.find("memory.episodeIdFor(projectId, arx_val_run, \"agente\")") != std::string::npos);
    CHECK(src.find("memory.recordValidation(projectId, arx_val_record, true)") != std::string::npos);
    CHECK(src.find("\"memoryValidatedReinforcement\":true") != std::string::npos);
    CHECK(src.find("\"memoryPromptCache\":true") != std::string::npos);
    CHECK(src.find("\"memorySources\":true") != std::string::npos);
    CHECK(src.find("\"memorySourcePaths\":[\"docs\"]") != std::string::npos);
    CHECK(src.find("\"memorySourceMaxFileBytes\":4096") != std::string::npos);
    CHECK(src.find("\"memorySourceMaxFiles\":7") != std::string::npos);
    // E3: indexacao automatica fora da busca, no fim da execucao.
    CHECK(src.find("memory.indexPending(projectId, 10000, 64)") != std::string::npos);
    CHECK(src.find("arx_mem_index();") != std::string::npos);
    CHECK(src.find("ARESTRIX_MEMORY_DISABLE") != std::string::npos);
    CHECK(src.find("recordBriefHits(projectId, taskforge::rt::currentRunId(\"agente\"), \"agente\", arx_brief_info)") != std::string::npos);
    CHECK(src.find("\"memoryEnabled\":true") != std::string::npos);
    CHECK(src.find("\"memoryTaskType\":\"agente\"") != std::string::npos);
    CHECK(src.find("\"memoryMaxLessonsPerRun\":5") != std::string::npos);
    CHECK(src.find("\"memoryMaxLessonChars\":1234") != std::string::npos);
    CHECK(src.find("\"memoryWriteKeys\"") == std::string::npos);
    CHECK(src.find("\"memory_search\"") != std::string::npos);
    CHECK(src.find("\"memory_propose_lesson\"") != std::string::npos);
    CHECK(src.find("runAgent(\"agente\", \"Agente\"") != std::string::npos);
    CHECK(src.find("arx_mem_ctx, std::string(), taskforge::memory::briefInfoToJson(arx_brief_info).dump()") != std::string::npos);
    CHECK(src.find("catch (const taskforge::rt::AgentFailure& arx_agent_err)") != std::string::npos);
    CHECK(src.find("isInfrastructureErrorClass(arx_agent_err.errorClass())") != std::string::npos);
    CHECK(src.find("catch (const std::exception& arx_mem_err)") != std::string::npos);
    CHECK(src.find("proposeLesson(projectId, \"svg_typography\", \"agent_failure\"") != std::string::npos);
    CHECK(src.find("#include \"rt/MemoryFailure.hpp\"") != std::string::npos);
    CHECK(src.find("setWorking(projectId, arx_item_id, \"last_stage\"") == std::string::npos);
    CHECK(src.find("memory.clearSession(projectId)") != std::string::npos);

    // A/B configurado no projeto (sem env): desliga brief/ferramentas, mantém metricas.
    json offSchema = schema;
    offSchema["metadata"]["globalDefaults"] = json{{"memory", json{{"measurementMode", "memory_off"},
                                                                   {"recordMetrics", true}}}};
    taskforge::core::Graph offGraph;
    offGraph.fromJson(offSchema);
    std::string offSrc = TaskflowGenerator::generateSource(offGraph);
    CHECK(offSrc.find("\"memoryForceDisabled\":true") != std::string::npos);
    CHECK(offSrc.find("\"memoryEnabled\":false") != std::string::npos);
    CHECK(offSrc.find("\"memory_search\"") == std::string::npos);
    CHECK(offSrc.find("memory.buildBrief(") == std::string::npos);
    CHECK(offSrc.find("ARESTRIX_MEMORY_METRICS") == std::string::npos);
    CHECK(offSrc.find("const bool arx_mem_active = false && !arx_mem_disabled;") != std::string::npos);

    // Blackboard fora do modo simples: nao ha escrita automatica de last_stage.
    json noLastSchema = schema;
    for (auto& node : noLastSchema["nodes"]) {
        if (node.value("id", std::string()) == "agente") {
            node["agentSettings"]["memory"]["writeKeys"] = json::array({"resumo"});
        }
    }
    taskforge::core::Graph noLastGraph;
    noLastGraph.fromJson(noLastSchema);
    std::string noLastSrc = TaskflowGenerator::generateSource(noLastGraph);
    CHECK(noLastSrc.find("setWorking(projectId, arx_item_id, \"last_stage\"") == std::string::npos);
    CHECK(noLastSrc.find("\"memoryWriteKeys\"") == std::string::npos);

    // Novo modelo: modo + tema, sem enabled/persistent/recordLessons por vertice.
    json modeSchema = schema;
    modeSchema["nodes"][1]["agentSettings"]["memory"] = json{
        {"mode", "learn"}, {"theme", "svg_typography"}, {"taskType", "svg_review"},
        {"contextBudgetTokens", 600}, {"maxLessonsPerRun", 5}, {"maxLessonChars", 1234}};
    taskforge::core::Graph modeGraph;
    modeGraph.fromJson(modeSchema);
    std::string modeSrc = TaskflowGenerator::generateSource(modeGraph);
    CHECK(modeSrc.find("\"memoryEnabled\":true") != std::string::npos);
    CHECK(modeSrc.find("\"memoryWriteEnabled\":true") != std::string::npos);
    CHECK(modeSrc.find("\"memoryMode\":\"learn\"") != std::string::npos);
    CHECK(modeSrc.find("\"memoryTaskType\":\"svg_review\"") != std::string::npos);
    CHECK(modeSrc.find("memory.buildBrief(projectId, arx_item_id, std::vector<std::string>{\"svg_typography\"}, "
                       "std::vector<std::string>{}, 600, true, false, &arx_brief_info, \"svg_review\", \"\", "
                       "taskforge::rt::currentRunId(\"agente\"), \"agente\")") != std::string::npos);
    CHECK(modeSrc.find("\"memory_propose_lesson\"") != std::string::npos);
    CHECK(modeSrc.find("\"memory_state_set\"") != std::string::npos);
    CHECK(modeSrc.find("\"memory_state_get\"") != std::string::npos);
    CHECK(modeSrc.find("const bool arx_mem_persistent = arx_mem_active && (arx_mem_learns || arx_mem_has_db);") != std::string::npos);

    json consultSchema = modeSchema;
    consultSchema["nodes"][1]["agentSettings"]["memory"]["mode"] = "consult";
    taskforge::core::Graph consultGraph;
    consultGraph.fromJson(consultSchema);
    std::string consultSrc = TaskflowGenerator::generateSource(consultGraph);
    CHECK(consultSrc.find("\"memoryEnabled\":true") != std::string::npos);
    CHECK(consultSrc.find("\"memoryWriteEnabled\":false") != std::string::npos);
    CHECK(consultSrc.find("\"memory_propose_lesson\"") == std::string::npos);
    CHECK(consultSrc.find("\"memory_state_set\"") == std::string::npos);
    CHECK(consultSrc.find("\"memory_state_get\"") != std::string::npos);
    CHECK(consultSrc.find("catch (const std::exception& arx_mem_err)") == std::string::npos);

    // O portao de politica da memoria chega ao spec do agente com provedor/modelo
    // configuraveis; trocar Jev por local/API e apenas configuracao.
    json gateSchema = consultSchema;
    gateSchema["nodes"][1]["agentSettings"]["memory"]["gate"] = json{
        {"mode", "enforce"}, {"provider", "jev"}, {"model", "system-one"},
        {"maxSearches", 2}, {"maxBriefChars", 1200}};
    taskforge::core::Graph gateGraph;
    gateGraph.fromJson(gateSchema);
    std::string gateSrc = TaskflowGenerator::generateSource(gateGraph);
    CHECK(gateSrc.find("\"memoryGate\":{") != std::string::npos);
    CHECK(gateSrc.find("\"mode\":\"enforce\"") != std::string::npos);
    CHECK(gateSrc.find("\"provider\":\"jev\"") != std::string::npos);
    CHECK(gateSrc.find("\"model\":\"system-one\"") != std::string::npos);

    json offModeSchema = modeSchema;
    offModeSchema["nodes"][1]["agentSettings"]["memory"]["mode"] = "off";
    taskforge::core::Graph offModeGraph;
    offModeGraph.fromJson(offModeSchema);
    std::string offModeSrc = TaskflowGenerator::generateSource(offModeGraph);
    CHECK(offModeSrc.find("\"memoryEnabled\":false") != std::string::npos);
    CHECK(offModeSrc.find("memory.buildBrief(") == std::string::npos);
    CHECK(offModeSrc.find("\"memory_search\"") == std::string::npos);

    // recordMetrics nao forca mais a persistencia do conhecimento.
    json metricsSchema = offModeSchema;
    metricsSchema["metadata"]["globalDefaults"] = json{{"memory", json{{"recordMetrics", true}}}};
    taskforge::core::Graph metricsGraph;
    metricsGraph.fromJson(metricsSchema);
    std::string metricsSrc = TaskflowGenerator::generateSource(metricsGraph);
    CHECK(metricsSrc.find("const bool arx_mem_active = false && !arx_mem_disabled;") != std::string::npos);
    CHECK(metricsSrc.find("ARESTRIX_MEMORY_METRICS") == std::string::npos);
}

TEST(generator_resolves_default_memory_theme_from_skill_label_and_id) {
    using taskforge::compiler::TaskflowGenerator;
    using taskforge::core::Graph;

    auto sourceFor = [](const json& agentSettings, const std::string& label,
                        const std::string& id) {
        json schema = {
            {"version", "1.0.0"},
            {"metadata", {{"graphName", "MemoryTheme"}, {"description", ""},
                          {"targetStandard", "C++20"},
                          {"compilerConfig", {{"compiler", "msvc"}, {"cppStandard", "C++20"},
                                              {"buildSystem", "cmake"},
                                              {"taskflowIncludePath", "third_party/taskflow"},
                                              {"outputBinaryName", "m"}, {"enableOpenMP", false},
                                              {"enableCuda", false}, {"extraFlags", json::array()}}},
                          {"version", "1"}, {"projectId", "theme-test"},
                          {"globalDefaults", {{"memory", {{"enabled", false}}}}}}},
            {"nodes", json::array({json{
                {"id", id}, {"label", label}, {"type", "agent"},
                {"position", {{"x", 0}, {"y", 0}}},
                {"inputs", json::array()}, {"outputs", json::array()},
                {"parameters", json::object()}, {"customLambdaBody", ""},
                {"agentSettings", agentSettings}}})},
            {"edges", json::array()}};
        Graph graph;
        graph.fromJson(schema);
        return TaskflowGenerator::generateSource(graph);
    };

    json base = {{"inheritMemory", false},
                 {"memory", {{"enabled", true}, {"persistent", true}, {"mode", "consult"}}}};

    json withSkill = base;
    withSkill["skills"] = json::array({json{{"id", "revisor"}, {"name", "Revisor de SVG"}}});
    withSkill["activeSkillId"] = "revisor";
    std::string src = sourceFor(withSkill, "Auditor", "auditor");
    CHECK(src.find("\"memoryDomains\":[\"revisor_de_svg\"]") != std::string::npos);

    src = sourceFor(base, "Auditor de Conteúdo", "auditor");
    CHECK(src.find("\"memoryDomains\":[\"auditor_de_conteudo\"]") != std::string::npos);

    src = sourceFor(base, "!!!", "auditor");
    CHECK(src.find("\"memoryDomains\":[\"auditor\"]") != std::string::npos);

    json explicitTheme = withSkill;
    explicitTheme["memory"]["theme"] = "svg_typography";
    src = sourceFor(explicitTheme, "Auditor", "auditor");
    CHECK(src.find("\"memoryDomains\":[\"svg_typography\"]") != std::string::npos);
}

TEST(generator_emits_context_compression_section) {
    using taskforge::compiler::TaskflowGenerator;
    auto port = [](const char* id, const char* name, const char* dir, const char* type) {
        return json{{"id", id}, {"name", name}, {"direction", dir}, {"type", type}};
    };
    const json compression = json{{"enabled", true}, {"minBlockTokens", 4096}};
    const json agentSettings = json{{"inheritCompression", false}, {"compression", compression}};
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "compression"}, {"description", ""}, {"targetStandard", "C++20"},
                      {"compilerConfig", {{"compiler", "msvc"}, {"cppStandard", "C++20"}, {"buildSystem", "cmake"},
                                          {"taskflowIncludePath", "third_party/taskflow"}, {"outputBinaryName", "c"},
                                          {"enableOpenMP", false}, {"enableCuda", false}, {"extraFlags", json::array()}}},
                      {"version", "1"}, {"projectId", "proj-compress"}, {"globalDefaults", json::object()}}},
        {"nodes", json::array({
            json{{"id", "agente"}, {"label", "Agente"}, {"type", "agent"}, {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array({port("agente_in", "in", "input", "flow")})},
                 {"outputs", json::array({port("agente_out", "out", "output", "flow")})},
                 {"parameters", json::object()}, {"customLambdaBody", ""},
                 {"agentSettings", agentSettings}}
                 })},
        {"edges", json::array()}};
    taskforge::core::Graph graphWithCompression;
    graphWithCompression.fromJson(schema);
    const std::string src = TaskflowGenerator::generateSource(graphWithCompression);
    CHECK(src.find("\"compression\":{\"enabled\":true") != std::string::npos);
    CHECK(src.find("\"minBlockTokens\":4096") != std::string::npos);

    // Sem a secao, o runtime recebe um objeto vazio e mantem a compactacao desligada.
    schema["nodes"][0]["agentSettings"] = json::object();
    taskforge::core::Graph graphPlain;
    graphPlain.fromJson(schema);
    const std::string plainSrc = TaskflowGenerator::generateSource(graphPlain);
    CHECK(plainSrc.find("\"compression\":{}") != std::string::npos);
}

TEST(generator_emits_memory_context_compaction_switch) {
    using taskforge::compiler::TaskflowGenerator;
    auto port = [](const char* id, const char* name, const char* dir, const char* type) {
        return json{{"id", id}, {"name", name}, {"direction", dir}, {"type", type}};
    };
    const json compaction = json{{"enabled", true}, {"keepRecentMessages", 3},
                                 {"minChars", 250}, {"maxSummaryChars", 900},
                                 {"maxSummaryTokens", 220}, {"maxItems", 8}};
    const json memory = json{{"mode", "consult"}, {"contextCompaction", compaction}};
    const json agentSettings = json{{"inheritMemory", false}, {"memory", memory}};
    json schema = {
        {"version", "1.0.0"},
        {"metadata", {{"graphName", "compaction"}, {"description", ""},
                      {"targetStandard", "C++20"},
                      {"compilerConfig", {{"compiler", "msvc"}, {"cppStandard", "C++20"},
                                          {"buildSystem", "cmake"},
                                          {"taskflowIncludePath", "third_party/taskflow"},
                                          {"outputBinaryName", "c"},
                                          {"enableOpenMP", false}, {"enableCuda", false},
                                          {"extraFlags", json::array()}}},
                      {"version", "1"}, {"projectId", "proj-compaction"},
                      {"globalDefaults", json::object()}}},
        {"nodes", json::array({
            json{{"id", "agente"}, {"label", "Agente"}, {"type", "agent"},
                 {"position", {{"x", 0}, {"y", 0}}},
                 {"inputs", json::array({port("agente_in", "in", "input", "flow")})},
                 {"outputs", json::array({port("agente_out", "out", "output", "flow")})},
                 {"parameters", json::object()}, {"customLambdaBody", ""},
                 {"agentSettings", agentSettings}}})},
        {"edges", json::array()}};
    taskforge::core::Graph graph;
    graph.fromJson(schema);
    const std::string src = TaskflowGenerator::generateSource(graph);
    CHECK(src.find("\"memoryContextCompaction\":true") != std::string::npos);
    CHECK(src.find("\"memoryCompactionKeepRecent\":3") != std::string::npos);
    CHECK(src.find("\"memoryCompactionMinChars\":250") != std::string::npos);
    CHECK(src.find("\"memoryCompactionMaxChars\":900") != std::string::npos);
    CHECK(src.find("\"memoryCompactionMaxTokens\":220") != std::string::npos);
    CHECK(src.find("\"memoryCompactionMaxItems\":8") != std::string::npos);

    // Sem contextCompaction, o interruptor chega desligado ao runtime.
    schema["nodes"][0]["agentSettings"]["memory"] = json{{"mode", "consult"}};
    taskforge::core::Graph plain;
    plain.fromJson(schema);
    const std::string plainSrc = TaskflowGenerator::generateSource(plain);
    CHECK(plainSrc.find("\"memoryContextCompaction\":false") != std::string::npos);
}

TEST(memory_store_working_lessons_temporal_and_usage) {
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryUsageRecord;
    const fs::path dir = makeTempDir("memory-store");
    MemoryStore store((dir / "memory.db").string());
    std::string error;
    CHECK(store.open(error));
    CHECK(store.ensureScope("project:teste", "project", "", "teste"));

    CHECK(store.setWorking("project:teste", "item-1", "resumo", taskforge::Json("valor")));
    CHECK(store.setWorking("project:teste", "item-1", "ignorado", taskforge::Json("segredo")));
    CHECK(store.getWorking("project:teste", "item-1", "resumo") == taskforge::Json("valor"));
    auto snapshot = store.workingSnapshot("project:teste", "item-1", {"resumo"});
    CHECK(snapshot["resumo"] == taskforge::Json("valor"));
    CHECK(!snapshot.contains("ignorado"));
    auto full = store.workingSnapshot("project:teste", "item-1");
    CHECK(full.contains("ignorado"));

    const std::string lesson1 = store.recordLesson("project:teste", "svg", "auditoria", "REGRA-XYZ", "src");
    const std::string lesson2 = store.recordLesson("project:teste", "svg", "auditoria", "REGRA-XYZ", "src");
    CHECK(!lesson1.empty() && lesson1 == lesson2);
    CHECK(store.getLessons("project:teste", "svg").size() == 1);
    const std::string lessonNew = store.recordLesson("project:teste", "svg", "auditoria", "REGRA-NOVA", "src2");
    CHECK(!lessonNew.empty());
    auto ordered = store.getLessons("project:teste", "svg");
    CHECK(ordered.size() == 2 && ordered[0].id == lessonNew);   // mais recente primeiro
    CHECK(store.formatLessons("project:teste", {"svg"}).find("REGRA-XYZ") != std::string::npos);
    CHECK(store.formatLessons("project:teste", {"outro"}).empty());

    CHECK(store.recordHit("project:teste", "run-1", "node-a", lessonNew, "lesson", true, false));
    CHECK(store.markHitsUsed("project:teste", "run-1", "node-a", {lessonNew}) == 1);
    CHECK(store.finishHits("project:teste", "run-1", "node-a", "success"));
    auto hits = store.hitSummary("project:teste");
    CHECK(hits["injected"] == 1 && hits["used"] == 1 && hits["successHits"] == 1);

    const std::string a = store.ensureNode("project:teste", "node-a", "project", "Alpha");
    const std::string b = store.ensureNode("project:teste", "node-b", "library", "Biblioteca Y");
    const std::string c = store.ensureNode("project:teste", "node-c", "library", "Biblioteca Z");
    CHECK(!a.empty() && !b.empty() && !c.empty());

    const std::string oldEdge = store.recordEdge("project:teste", a, b, "USES", taskforge::Json(),
                                                 "2026-01-01T00:00:00Z", "2026-09-30T23:59:59Z");
    const std::string newEdge = store.recordEdge("project:teste", a, c, "USES", taskforge::Json(),
                                                 "2026-10-01T00:00:00Z", "");
    CHECK(!oldEdge.empty() && !newEdge.empty());

    auto before = store.neighbors("project:teste", a, 1, "2026-06-01T00:00:00Z");
    CHECK(before.size() == 1 && before[0].id == oldEdge);
    auto after = store.neighbors("project:teste", a, 1, "2026-10-15T00:00:00Z");
    CHECK(after.size() == 1 && after[0].id == newEdge);

    auto search = store.searchEdges("project:teste", "Alpha", 10);
    CHECK(!search.empty());
    CHECK(store.invalidateEdge(oldEdge, "2026-09-30T23:59:59Z", "migracao"));
    auto superseded = store.neighbors("project:teste", a, 1, "2026-06-01T00:00:00Z");
    CHECK(superseded.empty());

    MemoryUsageRecord usage;
    usage.scopeId = "project:teste";
    usage.nodeId = "node-a";
    usage.provider = "deepseek";
    usage.model = "deepseek-flash";
    usage.promptTokens = 100;
    usage.completionTokens = 20;
    usage.totalTokens = 120;
    usage.cachedTokens = 80;
    usage.cacheWriteTokens = 10;
    usage.calls = 1;
    usage.memoryContextChars = 50;
    usage.memoryEnabled = 1;
    usage.retries = 2;
    usage.outcome = "success";
    CHECK(store.recordUsage(usage));
    auto summary = store.usageSummary("project:teste");
    CHECK(summary["runs"] == 1);
    CHECK(summary["promptTokens"] == 100);
    CHECK(summary["totalTokens"] == 120);
    CHECK(summary["cachedTokens"] == 80);
    CHECK(summary["cacheWriteTokens"] == 10);
    CHECK(summary["successRuns"] == 1);
    CHECK(summary["failureRuns"] == 0);
    CHECK(summary["retries"] == 2);

    store.close();
    fs::remove_all(dir);
}

TEST(memory_store_enforces_project_lesson_cap) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-lesson-cap");
    MemoryStore store((dir / "memory.db").string(), 2);
    std::string error;
    CHECK(store.open(error));
    CHECK(store.ensureScope("project:cap", "project", "", "cap"));

    CHECK(!store.recordLesson("project:cap", "cap", "manual", "REGRA-CAP-1", "seed").empty());
    CHECK(!store.recordLesson("project:cap", "cap", "manual", "REGRA-CAP-2", "seed").empty());
    CHECK(store.recordLesson("project:cap", "cap", "manual", "REGRA-CAP-3", "seed").empty());
    CHECK(store.activeLessonCount("project:cap") == 2);

    // Restauracao/migracao pode reconstruir um projeto acima do teto de agentes.
    CHECK(!store.recordLesson("project:cap", "cap", "manual", "REGRA-CAP-RESTORE", "seed",
                              "snapshot_restore").empty());
    CHECK(store.activeLessonCount("project:cap") == 3);

    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_sanitizer_redacts_known_secrets) {
    using taskforge::memory::sanitizeJsonInPlace;
    using taskforge::memory::sanitizeText;

    const std::string secret = "sk-proj-" + std::string(40, 'a');
    const std::string awsKey = "AKIA" + std::string("ABCDEFGHIJKLMNOP");
    auto result = sanitizeText("chave " + secret + " e Bearer abcdefgh12345678 e AIza" + std::string(35, 'b') +
                               " e " + awsKey + " e ghp_" + std::string(30, 'c'));
    CHECK(result.redacted);
    CHECK(result.text.find("sk-proj-") == std::string::npos);
    CHECK(result.text.find("Bearer abc") == std::string::npos);
    CHECK(result.text.find("AIza") == std::string::npos);
    CHECK(result.text.find("AKIA") == std::string::npos);
    CHECK(result.text.find("ghp_") == std::string::npos);
    CHECK(result.text.find("[REDACTED]") != std::string::npos);

    auto assignment = sanitizeText("api_key=" + secret + " token: " + secret + " ?token=" + secret);
    CHECK(assignment.text.find(secret) == std::string::npos);
    CHECK(assignment.text.find("api_key=[REDACTED]") != std::string::npos);
    CHECK(assignment.text.find("?token=[REDACTED]") != std::string::npos);

    const std::string privateKeyText = "-----BEGIN " + std::string("RSA PRIVATE KEY") +
        "-----\nMIIEow\n-----END " + std::string("RSA PRIVATE KEY") + "-----";
    auto privateKey = sanitizeText(privateKeyText);
    CHECK(privateKey.text.find("MIIEow") == std::string::npos);
    CHECK(privateKey.text.find("[REDACTED PRIVATE KEY]") != std::string::npos);

    auto normal = sanitizeText("texto normal, sem segredo");
    CHECK(!normal.redacted);
    CHECK(normal.text == "texto normal, sem segredo");

    auto truncated = sanitizeText(std::string(50, 'x'), 10);
    CHECK(truncated.truncated);
    CHECK(truncated.text.size() == 10);

    taskforge::Json nested = taskforge::Json::object();
    nested["error"] = "Bearer " + std::string(30, 'z');
    nested["items"] = taskforge::Json::array({taskforge::Json("chave " + secret)});
    CHECK(sanitizeJsonInPlace(nested) >= 2);
    CHECK(nested.dump().find(secret) == std::string::npos);
    CHECK(nested.dump().find("Bearer " + std::string(30, 'z')) == std::string::npos);
}

TEST(memory_store_sanitizes_secrets) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-sanitize");
    MemoryStore store((dir / "memory.db").string());
    std::string error;
    CHECK(store.open(error));
    CHECK(store.ensureScope("project:sanitize", "project", "", "sanitize"));

    const std::string secret = "sk-proj-" + std::string(40, 'a');
    CHECK(!store.recordLesson("project:sanitize", "seguranca", "Bearer " + secret,
                              "Nunca gravar " + secret, "seed").empty());
    auto lessons = store.getLessons("project:sanitize", "seguranca");
    CHECK(lessons.size() == 1);
    CHECK(lessons[0].lessonRule.find(secret) == std::string::npos);
    CHECK(lessons[0].lessonRule.find("[REDACTED]") != std::string::npos);
    CHECK(lessons[0].triggerError.find(secret) == std::string::npos);

    CHECK(store.setWorking("project:sanitize", "pipeline", "token", taskforge::Json("valor " + secret)));
    auto working = store.getWorking("project:sanitize", "pipeline", "token");
    CHECK(working.is_string());
    CHECK(working.str().find(secret) == std::string::npos);
    CHECK(working.str().find("[REDACTED]") != std::string::npos);

    const std::string a = store.ensureNode("project:sanitize", "node-sanitize-a", "project", "Alpha");
    const std::string b = store.ensureNode("project:sanitize", "node-sanitize-b", "library",
                                           "Biblioteca " + secret);
    CHECK(!a.empty() && !b.empty());
    taskforge::Json value = taskforge::Json("Bearer " + secret);
    taskforge::Json meta = taskforge::Json::object();
    meta["note"] = "api_key=" + secret;
    CHECK(!store.recordEdge("project:sanitize", a, b, "USES", value, "2020-01-01T00:00:00Z", "",
                            0.9, "active", "test", "", meta).empty());
    auto edges = store.neighbors("project:sanitize", a, 1);
    CHECK(edges.size() == 1);
    CHECK(edges[0].valueJson.find(secret) == std::string::npos);
    CHECK(edges[0].metadata.find(secret) == std::string::npos);

    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_store_purge_removes_all_cognitive_and_telemetry_data) {
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryUsageRecord;
    const fs::path dir = makeTempDir("memory-purge");
    MemoryStore store((dir / "memory.db").string());
    std::string error;
    CHECK(store.open(error));
    CHECK(store.ensureScope("project:purge", "project", "", "purge"));

    const std::string lesson = store.recordLesson("project:purge", "purge", "manual", "REGRA-PURGE", "seed");
    CHECK(!lesson.empty());
    CHECK(store.setWorking("project:purge", "pipeline", "resumo", taskforge::Json("valor")));
    const std::string a = store.ensureNode("project:purge", "node-purge-a", "project", "Alpha");
    const std::string b = store.ensureNode("project:purge", "node-purge-b", "library", "Beta");
    CHECK(!a.empty() && !b.empty());
    CHECK(!store.recordEdge("project:purge", a, b, "USES", taskforge::Json("x"),
                            "2020-01-01T00:00:00Z", "", 0.8, "active", "test").empty());
    CHECK(!store.recordEpisode("project:purge", "run-purge", "node", "pipeline", "test", "episodio").empty());
    CHECK(store.recordHit("project:purge", "run-purge", "node", lesson, "lesson", true, false));
    MemoryUsageRecord usage;
    usage.scopeId = "project:purge";
    usage.runId = "run-purge";
    usage.nodeId = "node";
    usage.provider = "test";
    usage.model = "test";
    usage.totalTokens = 10;
    usage.outcome = "success";
    CHECK(store.recordUsage(usage));

    CHECK(store.purge("project:purge", taskforge::memory::MemoryPurgeOptions{false, true}));
    CHECK(store.activeLessonCount("project:purge") == 0);
    CHECK(store.getWorking("project:purge", "pipeline", "resumo").is_null());
    CHECK(store.usageSummary("project:purge")["runs"] == 0);
    CHECK(store.hitSummary("project:purge")["hits"] == 0);
    CHECK(store.neighbors("project:purge", a, 1).empty());

    // O escopo continua utilizavel depois do expurgo.
    CHECK(!store.recordLesson("project:purge", "purge", "manual", "REGRA-POS-PURGE", "seed").empty());

    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_store_prune_removes_only_old_telemetry) {
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryUsageRecord;
    const fs::path dir = makeTempDir("memory-prune");
    const fs::path db = dir / "memory.db";
    const std::string scope = "project:prune";

    {
        MemoryStore store(db.string());
        std::string error;
        CHECK(store.open(error));
        CHECK(store.ensureScope(scope, "project", "", "prune"));
        CHECK(!store.recordEpisode(scope, "run-old", "node", "pipeline", "test", "episodio antigo").empty());
        CHECK(store.recordHit(scope, "run-old", "node", "mem-old", "lesson", true, false));
        MemoryUsageRecord usage;
        usage.scopeId = scope;
        usage.runId = "run-old";
        usage.nodeId = "node";
        usage.provider = "test";
        usage.model = "test";
        usage.totalTokens = 10;
        usage.outcome = "success";
        CHECK(store.recordUsage(usage));
        store.close();
    }

    sqlite3* raw = nullptr;
    CHECK(sqlite3_open_v2(db.string().c_str(), &raw, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK);
    CHECK(sqlite3_exec(raw,
        "UPDATE memory_episode SET created_at='2000-01-01T00:00:00Z' WHERE scope_id='project:prune';"
        "UPDATE memory_hit SET created_at='2000-01-01T00:00:00Z' WHERE scope_id='project:prune';"
        "UPDATE memory_usage SET created_at='2000-01-01T00:00:00Z' WHERE scope_id='project:prune';",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(raw);

    {
        MemoryStore store(db.string());
        std::string error;
        CHECK(store.open(error));
        auto pruned = store.prune(scope, 30);
        CHECK(pruned.episodes == 1);
        CHECK(pruned.hits == 1);
        CHECK(pruned.usage == 1);
        CHECK(store.usageSummary(scope)["runs"] == 0);
        CHECK(store.hitSummary(scope)["hits"] == 0);

        CHECK(!store.recordEpisode(scope, "run-new", "node", "pipeline", "test", "episodio novo").empty());
        auto again = store.prune(scope, 30);
        CHECK(again.episodes == 0 && again.hits == 0 && again.usage == 0);
        store.close();
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_service_clear_session_resets_ephemeral_store) {
    using taskforge::memory::MemoryService;
    auto& memory = MemoryService::getInstance();
    memory.closeProject("ephemeral-reset");
    CHECK(memory.configure("ephemeral-reset", false, ""));
    CHECK(!memory.isPersistent("ephemeral-reset"));
    CHECK(memory.setWorking("ephemeral-reset", "pipeline", "resumo", taskforge::Json("valor")));
    CHECK(memory.getWorking("ephemeral-reset", "pipeline", "resumo") == taskforge::Json("valor"));
    CHECK(memory.clearSession("ephemeral-reset"));
    CHECK(memory.getWorking("ephemeral-reset", "pipeline", "resumo").is_null());
    memory.closeProject("ephemeral-reset");
}

TEST(runtime_item_id_and_input_hash_are_canonical) {
    using taskforge::rt::canonicalInputHash;
    using taskforge::rt::currentItemId;

    const std::string oldItem = taskforge::platform::getEnv("ARESTRIX_ITEM_ID");
    taskforge::platform::setProcessEnv("ARESTRIX_ITEM_ID", "item-42");
    CHECK(currentItemId("pipeline") == "item-42");
    taskforge::platform::setProcessEnv("ARESTRIX_ITEM_ID", "");
    CHECK(currentItemId("pipeline") == "pipeline");
    taskforge::platform::setProcessEnv("ARESTRIX_ITEM_ID", oldItem);

    const std::string a = canonicalInputHash("node", "item", "input");
    CHECK(a.size() == 64);
    CHECK(a == canonicalInputHash("node", "item", "input"));
    CHECK(a != canonicalInputHash("node", "item-2", "input"));
    CHECK(a != canonicalInputHash("node", "item", "input-2"));
    CHECK(a != canonicalInputHash("node-2", "item", "input"));
}

TEST(memory_service_non_persistent_never_touches_project_database) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path dir = fs::temp_directory_path() / ("arx_test_memory_a0_" + stamp);
    fs::path memoryDir = dir / ".arestrix" / "memory";
    fs::create_directories(memoryDir);
    const fs::path dbPath = memoryDir / "memory.db";
    const std::string pId = "a0-guard-" + stamp;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);

    // 1) Cria conhecimento persistente.
    CHECK(memory.configure(pId, true, dbPath.string()));
    CHECK(memory.recordLesson(pId, "svg_typography", "sombra em texto",
                              "nao usar sombra em texto") != std::string());
    CHECK(memory.getLessons(pId).size() == 1);
    memory.closeProject(pId);
    CHECK(fs::exists(dbPath));
    const auto mtimeBefore = fs::last_write_time(dbPath);

    // 2) Simula o main gerado: regime nao persistente recebendo o caminho do
    // arquivo real. O servico deve usar :memory: e nao tocar no arquivo.
    CHECK(memory.configure(pId, false, dbPath.string()));
    CHECK(!memory.isPersistent(pId));
    CHECK(memory.databasePath(pId) == ":memory:");
    CHECK(memory.getLessons(pId).empty());
    CHECK(memory.clearSession(pId));
    memory.closeProject(pId);

    // 3) O banco real permanece intacto e ainda tem a licao.
    CHECK(fs::exists(dbPath));
    CHECK(fs::last_write_time(dbPath) == mtimeBefore);
    CHECK(memory.configure(pId, true, dbPath.string()));
    CHECK(memory.getLessons(pId).size() == 1);
    memory.closeProject(pId);

    // 4) Um caminho inexistente nao pode ser criado por um regime efemero.
    const fs::path missing = memoryDir / "nao-criar.db";
    const std::string pId2 = "a0-missing-" + stamp;
    memory.closeProject(pId2);
    CHECK(!fs::exists(missing));
    CHECK(memory.configure(pId2, false, missing.string()));
    CHECK(memory.databasePath(pId2) == ":memory:");
    CHECK(!fs::exists(missing));
    memory.closeProject(pId2);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_freeze_knowledge_creates_consistent_copy) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path dir = fs::temp_directory_path() / ("arx_test_memory_freeze_" + stamp);
    const fs::path dbPath = dir / ".arestrix" / "memory" / "memory.db";
    const fs::path frozenPath = dir / ".arestrix" / "telemetry" / "ab" / "frozen.db";
    const std::string pId = "freeze-" + stamp;
    const std::string scope = "project:" + pId;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, dbPath.string()));
    CHECK(!memory.recordLesson(pId, "svg", "manual", "regra congelada").empty());

    std::string fingerprint;
    std::string error;
    CHECK(memory.freezeKnowledge(pId, frozenPath.string(), fingerprint, error));
    CHECK(error.empty());
    CHECK(fingerprint.size() == 64);
    CHECK(fs::exists(frozenPath));

    MemoryStore frozen(frozenPath.string());
    std::string openError;
    CHECK(frozen.open(openError));
    CHECK(frozen.getLessons(scope).size() == 1);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_telemetry_is_separate_from_knowledge) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryUsageRecord;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_memory_telemetry_" + stamp);
    const fs::path knowledgePath = root / ".arestrix" / "memory" / "memory.db";
    const fs::path telemetryPath = root / ".arestrix" / "telemetry" / "telemetry.db";
    const std::string pId = "telemetry-separate-" + stamp;
    const std::string scope = "project:" + pId;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, knowledgePath.string()));
    CHECK(memory.configureTelemetry(pId, telemetryPath.string()));
    const std::string lessonId = memory.recordLesson(pId, "svg_typography", "sombra",
                                                     "nao usar sombra em texto");
    CHECK(!lessonId.empty());

    MemoryUsageRecord usage;
    usage.scopeId = pId;
    usage.runId = "run-telemetry";
    usage.nodeId = "node-telemetry";
    usage.provider = "test";
    usage.model = "test";
    usage.totalTokens = 42;
    usage.outcome = "success";
    CHECK(memory.recordUsage(usage));
    const std::string episodeId = memory.recordEpisode(pId, "run-telemetry", "node-telemetry",
                                                       "pipeline", "agent_success", "ok");
    CHECK(!episodeId.empty());
    taskforge::memory::MemoryBriefInfo brief;
    brief.lessonIds = {lessonId};
    CHECK(memory.recordBriefHits(pId, "run-telemetry", "node-telemetry", brief));

    CHECK(memory.telemetryDatabasePath(pId) == telemetryPath.string());
    CHECK(memory.usageSummary(pId)["runs"] == 1);
    CHECK(memory.hitSummary(pId)["hits"] == 1);
    CHECK(!memory.getEpisode(pId, episodeId).empty());
    memory.closeProject(pId);

    {
        MemoryStore knowledge(knowledgePath.string());
        std::string error;
        CHECK(knowledge.open(error));
        CHECK(knowledge.usageSummary(scope)["runs"] == 0);
        CHECK(knowledge.hitSummary(scope)["hits"] == 0);
    }
    {
        MemoryStore telemetry(telemetryPath.string());
        std::string error;
        CHECK(telemetry.open(error));
        CHECK(telemetry.usageSummary(scope)["runs"] == 1);
        CHECK(telemetry.hitSummary(scope)["hits"] == 1);
    }

    std::error_code ec;
    fs::remove_all(root, ec);
}

namespace {

// Provider deterministico para testar indexacao e fusao sem servidor externo.
class TestEmbeddingProvider : public taskforge::memory::IEmbeddingProvider {
public:
    explicit TestEmbeddingProvider(int delayMs = 0) : delayMs_(delayMs) {}
    bool available() const override { return true; }
    std::string modelId() const override { return "test-embed"; }
    int dim() const override { return 2; }
    bool embed(const std::vector<std::string>& texts, bool,
               std::vector<taskforge::memory::Embedding>& out,
               std::string& error) override {
        out.clear();
        if (delayMs_ > 0) std::this_thread::sleep_for(std::chrono::milliseconds(delayMs_));
        for (const auto& text : texts) {
            taskforge::memory::Embedding embedding;
            embedding.model = "test-embed";
            embedding.dim = 2;
            embedding.values = {1.0f, static_cast<float>((text.size() % 5) + 1)};
            out.push_back(std::move(embedding));
        }
        error.clear();
        return true;
    }

private:
    int delayMs_ = 0;
};

class FailingEmbeddingProvider : public taskforge::memory::IEmbeddingProvider {
public:
    bool available() const override { return true; }
    std::string modelId() const override { return "test-embed"; }
    int dim() const override { return 2; }
    bool embed(const std::vector<std::string>&, bool,
               std::vector<taskforge::memory::Embedding>& out, std::string& error) override {
        out.clear();
        error = "servidor de embeddings fora do ar";
        return false;
    }
};

} // namespace

TEST(memory_index_pending_partial_fusion_and_ready_state) {
    using taskforge::memory::EmbeddingConfig;
    using taskforge::memory::MemoryHitRef;
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_index_partial_" + stamp);
    const std::string pId = "index-partial-" + stamp;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, (root / "knowledge.db").string()));
    CHECK(memory.configureTelemetry(pId, (root / "telemetry.db").string()));

    EmbeddingConfig config;
    config.enabled = true;
    config.model = "test-embed";
    config.dim = 2;
    config.batchSize = 1;
    CHECK(memory.configureEmbeddings(pId, config));
    memory.setEmbeddingProvider(pId, std::make_shared<TestEmbeddingProvider>());

    const std::string alpha = memory.recordLesson(pId, "svg", "sombra",
                                                  "regra sombra alpha", "test");
    const std::string beta = memory.recordLesson(pId, "svg", "sombra",
                                                 "regra sombra beta", "test");
    CHECK(!alpha.empty() && !beta.empty());

    // Indexa apenas um dos dois: estado partial, mas a busca ja e hibrida.
    const auto first = memory.indexPending(pId, 60000, 1);
    CHECK(first.value("state", std::string()) == "partial");
    CHECK(first.value("indexed", 0LL) == 1);
    CHECK(first.value("pending", 0LL) == 1);

    std::vector<MemoryHitRef> hits;
    const std::string text = memory.searchContext(pId, "sombra", 10, {"svg"}, &hits);
    CHECK(text.find("alpha") != std::string::npos);
    CHECK(text.find("beta") != std::string::npos);
    // O fallback lexical inclui o cabecalho; a fusao hibrida nao.
    CHECK(text.find("RESULTADOS DA BUSCA") == std::string::npos);

    const auto second = memory.indexPending(pId, 60000, 0);
    CHECK(second.value("state", std::string()) == "ready");
    CHECK(second.value("indexed", 0LL) == 2);
    CHECK(second.value("pending", 0LL) == 0);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_index_pending_respects_object_and_time_budgets) {
    using taskforge::memory::EmbeddingConfig;
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_index_budget_" + stamp);
    const std::string pId = "index-budget-" + stamp;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, (root / "knowledge.db").string()));
    CHECK(memory.configureTelemetry(pId, (root / "telemetry.db").string()));

    EmbeddingConfig config;
    config.enabled = true;
    config.model = "test-embed";
    config.dim = 2;
    config.batchSize = 8;
    CHECK(memory.configureEmbeddings(pId, config));
    memory.setEmbeddingProvider(pId, std::make_shared<TestEmbeddingProvider>());

    bool seeded = true;
    for (int i = 0; i < 5000; ++i) {
        seeded = !memory.recordLesson(pId, "svg", "sombra",
                                      "regra " + std::to_string(i), "test").empty() && seeded;
    }
    CHECK(seeded);
    const auto capped = memory.indexPending(pId, 60000, 64);
    CHECK(capped.value("indexedThisRun", 0LL) == 64);
    CHECK(capped.value("pendingAfterRun", 0LL) == 4936);
    CHECK(capped.value("state", std::string()) == "partial");

    // Orcamento de tempo: provider lento, um objeto por lote.
    EmbeddingConfig slowConfig = config;
    slowConfig.batchSize = 1;
    CHECK(memory.configureEmbeddings(pId, slowConfig));
    memory.setEmbeddingProvider(pId, std::make_shared<TestEmbeddingProvider>(10));
    const auto timed = memory.indexPending(pId, 20, 100);
    CHECK(timed.value("stoppedByBudget", false));
    CHECK(timed.value("indexedThisRun", 0LL) < 100);
    CHECK(timed.value("state", std::string()) == "partial");

    // Servidor fora do ar: a rodada termina sem excecao e o estado fica failed.
    memory.setEmbeddingProvider(pId, std::make_shared<FailingEmbeddingProvider>());
    // Orcamento amplo para o carregamento dos pendentes mesmo sob instrumentacao (TSan).
    const auto failed = memory.indexPending(pId, 30000, 10);
    CHECK(!failed.value("ok", true));
    CHECK(failed.value("state", std::string()) == "failed");
    CHECK(failed.value("failedThisRun", 0LL) > 0);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_search_does_not_write_knowledge) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_search_readonly_" + stamp);
    const fs::path dbPath = root / "knowledge.db";
    const std::string pId = "search-readonly-" + stamp;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, dbPath.string()));
    CHECK(memory.configureTelemetry(pId, (root / "telemetry.db").string()));
    CHECK(!memory.recordLesson(pId, "svg", "sombra", "regra sombra leitura", "test").empty());

    sqlite3* observer = nullptr;
    CHECK(sqlite3_open_v2(dbPath.string().c_str(), &observer, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK);
    auto dataVersion = [&]() {
        sqlite3_stmt* st = nullptr;
        int value = 0;
        if (sqlite3_prepare_v2(observer, "PRAGMA data_version", -1, &st, nullptr) == SQLITE_OK &&
            sqlite3_step(st) == SQLITE_ROW) {
            value = sqlite3_column_int(st, 0);
        }
        if (st) sqlite3_finalize(st);
        return value;
    };
    const int beforeVersion = dataVersion();
    std::string hashError;
    const std::string beforeHash = taskforge::project::RunnerSecurity::sha256File(dbPath, hashError);
    CHECK(!beforeHash.empty());

    bool searchesOk = true;
    for (int i = 0; i < 100; ++i) {
        std::vector<taskforge::memory::MemoryHitRef> hits;
        const std::string text = memory.searchContext(pId, "sombra", 10, {"svg"}, &hits);
        searchesOk = !text.empty() && searchesOk;
    }
    CHECK(searchesOk);

    const int afterVersion = dataVersion();
    const std::string afterHash = taskforge::project::RunnerSecurity::sha256File(dbPath, hashError);
    CHECK(beforeVersion == afterVersion);
    CHECK(beforeHash == afterHash);
    sqlite3_close(observer);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_evidence_survives_prune_and_records_promotion_and_demotion) {
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_evidence_" + stamp);
    const fs::path knowledgePath = root / "knowledge.db";
    const fs::path telemetryPath = root / "telemetry.db";
    const std::string pId = "evidence-" + stamp;
    const std::string scope = "project:" + pId;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, knowledgePath.string()));
    CHECK(memory.configureTelemetry(pId, telemetryPath.string()));
    auto* store = memory.store(pId);
    CHECK(store != nullptr);

    const std::string lesson = memory.recordLesson(pId, "svg", "sombra",
                                                   "regra com evidencia", "test");
    CHECK(!lesson.empty());
    CHECK(!memory.evidenceFor(pId, "lesson", lesson).empty());

    const std::string playbook = store->recordPlaybook(
        scope, "evidence_task", "Evidence playbook",
        taskforge::Json::array({taskforge::Json{{"tool", "read"}}}),
        taskforge::Json::object(), 0.8, "active", "seed",
        taskforge::Json::array(), 1, 0);
    CHECK(!playbook.empty());
    CHECK(!memory.evidenceFor(pId, "playbook", playbook).empty());

    MemoryEpisodeRecord episode;
    episode.runId = "evidence-run";
    episode.nodeId = "agent";
    episode.kind = "agent_success";
    episode.content = "ok";
    episode.taskType = "evidence_task";
    episode.outcome = "success";
    episode.inputHash = "evidence-input";
    const std::string episodeId = memory.recordEpisode(pId, episode);
    CHECK(!episodeId.empty());

    // Promocao de proposta grava um segundo instantaneo, com o episodio de origem.
    taskforge::Json payload{{"subject", "Alpha"}, {"predicate", "USES"}, {"object", "Beta"}};
    taskforge::Json evidence = taskforge::Json::array(
        {taskforge::Json{{"kind", "test"}, {"ok", true}}});
    const std::string proposal = store->recordProposal(scope, "fact", payload, episodeId,
                                                       evidence, 0.9);
    CHECK(!proposal.empty());
    std::string promotionError;
    std::string promotedFact;
    CHECK(memory.promoteProposal(pId, proposal, "tester", promotionError, &promotedFact));
    CHECK(!promotedFact.empty());
    const auto factEvidence = memory.evidenceFor(pId, "fact", promotedFact);
    CHECK(!factEvidence.empty());
    bool hasPromote = false;
    for (const auto& item : factEvidence) if (item.action == "promote") hasPromote = true;
    CHECK(hasPromote);
    const auto lessonEvidenceBefore = memory.evidenceFor(pId, "lesson", lesson);
    const auto playbookEvidenceBefore = memory.evidenceFor(pId, "playbook", playbook);

    // Envelhece o episodio e roda a retencao: a telemetria some, a evidencia fica.
    {
        sqlite3* telemetry = nullptr;
        CHECK(sqlite3_open(telemetryPath.string().c_str(), &telemetry) == SQLITE_OK);
        CHECK(sqlite3_exec(telemetry,
                           "UPDATE memory_episode SET created_at='2000-01-01T00:00:00Z'",
                           nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close(telemetry);
    }
    const auto pruned = memory.prune(pId, 1);
    CHECK(pruned.episodes >= 1);
    CHECK(memory.evidenceFor(pId, "lesson", lesson).size() == lessonEvidenceBefore.size());
    CHECK(memory.evidenceFor(pId, "playbook", playbook).size() == playbookEvidenceBefore.size());
    CHECK(memory.evidenceFor(pId, "fact", promotedFact).size() == factEvidence.size());

    // Duas reprovacoes seguidas despromovem e deixam evidencia + auditoria.
    auto reject = [&](const std::string& input) {
        MemoryEpisodeRecord item;
        item.runId = "reject-" + input;
        item.nodeId = "agent";
        item.kind = "agent_success";
        item.content = "ok";
        item.taskType = "evidence_task";
        item.outcome = "success";
        item.inputHash = input;
        const std::string id = memory.recordEpisode(pId, item);
        CHECK(!id.empty());
        MemoryValidationRecord validation;
        validation.episodeId = id;
        validation.runId = item.runId;
        validation.nodeId = item.nodeId;
        validation.validatorId = "artifact-rules";
        validation.validatorVersion = "v1";
        validation.ok = false;
        validation.score = 0.0;
        CHECK(!memory.recordValidation(pId, validation).empty());
    };
    reject("reject-1");
    reject("reject-2");
    CHECK(memory.listPlaybooks(pId, "evidence_task", "active", 10).empty());
    const auto playbookEvidence = memory.evidenceFor(pId, "playbook", playbook);
    bool hasDemote = false;
    for (const auto& item : playbookEvidence) {
        if (item.action == "demote" && !item.ok) hasDemote = true;
    }
    CHECK(hasDemote);

    sqlite3* knowledge = nullptr;
    CHECK(sqlite3_open(knowledgePath.string().c_str(), &knowledge) == SQLITE_OK);
    sqlite3_stmt* audit = nullptr;
    CHECK(sqlite3_prepare_v2(knowledge,
                             "SELECT COUNT(*) FROM memory_audit WHERE action='auto_demote'",
                             -1, &audit, nullptr) == SQLITE_OK);
    CHECK(sqlite3_step(audit) == SQLITE_ROW && sqlite3_column_int(audit, 0) >= 1);
    sqlite3_finalize(audit);
    sqlite3_close(knowledge);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_evidence_schema_has_no_episode_or_edge_foreign_key) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_evidence_schema_" + stamp);
    const fs::path dbPath = root / "knowledge.db";
    const std::string pId = "evidence-schema-" + stamp;
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, dbPath.string()));
    memory.closeProject(pId);

    sqlite3* db = nullptr;
    CHECK(sqlite3_open_v2(dbPath.string().c_str(), &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK);
    sqlite3_stmt* st = nullptr;
    auto columnTextAt = [](sqlite3_stmt* statement, int index) {
        const unsigned char* value = sqlite3_column_text(statement, index);
        return value ? std::string(reinterpret_cast<const char*>(value)) : std::string();
    };
    CHECK(sqlite3_prepare_v2(db, "PRAGMA foreign_key_list(memory_evidence)", -1, &st, nullptr) == SQLITE_OK);
    bool referencesEpisodeOrEdge = false;
    while (sqlite3_step(st) == SQLITE_ROW) {
        const std::string table = columnTextAt(st, 2);
        if (table == "memory_episode" || table == "memory_edge") referencesEpisodeOrEdge = true;
    }
    sqlite3_finalize(st);
    CHECK(!referencesEpisodeOrEdge);
    CHECK(sqlite3_prepare_v2(db, "PRAGMA table_info(memory_evidence)", -1, &st, nullptr) == SQLITE_OK);
    bool hasTargetKind = false;
    bool hasTargetId = false;
    while (sqlite3_step(st) == SQLITE_ROW) {
        const std::string column = columnTextAt(st, 1);
        if (column == "target_kind") hasTargetKind = true;
        if (column == "target_id") hasTargetId = true;
    }
    sqlite3_finalize(st);
    sqlite3_close(db);
    CHECK(hasTargetKind && hasTargetId);

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_telemetry_hits_reinforce_knowledge) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_memory_reinforce_" + stamp);
    const fs::path knowledgePath = root / ".arestrix" / "memory" / "memory.db";
    const fs::path telemetryPath = root / ".arestrix" / "telemetry" / "telemetry.db";
    const std::string pId = "telemetry-reinforce-" + stamp;
    const std::string scope = "project:" + pId;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, knowledgePath.string()));
    CHECK(memory.configureTelemetry(pId, telemetryPath.string()));
    const std::string lessonId = memory.recordLesson(pId, "svg_typography", "sombra",
                                                     "nao usar sombra em texto");
    CHECK(!lessonId.empty());

    taskforge::memory::MemoryEdgeRecord before;
    CHECK(memory.store(pId)->getEdge(scope, lessonId, before));

    taskforge::memory::MemoryBriefInfo brief;
    brief.lessonIds = {lessonId};
    CHECK(memory.recordBriefHits(pId, "run-reinforce", "node-reinforce", brief));
    CHECK(memory.markHitsUsed(pId, "run-reinforce", "node-reinforce", {lessonId}) == 1);
    CHECK(memory.finishHits(pId, "run-reinforce", "node-reinforce", "success"));

    taskforge::memory::MemoryEdgeRecord edge;
    CHECK(memory.store(pId)->getEdge(scope, lessonId, edge));
    CHECK(edge.successCount == 1);
    CHECK(edge.failureCount == 0);
    CHECK(std::abs(edge.confidence - before.confidence) < 1e-9);
    CHECK(edge.utility > before.utility);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_search_hits_are_consulted_until_cited) {
    using taskforge::memory::MemoryEdgeRecord;
    using taskforge::memory::MemoryHitRef;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryUsageRecord;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_consulted_" + stamp);
    const std::string pId = "consulted-" + stamp;
    const std::string scope = "project:" + pId;
    const std::string run = "run-search";
    const std::string node = "node-search";

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, (root / "knowledge.db").string()));
    CHECK(memory.configureTelemetry(pId, (root / "telemetry.db").string()));

    const std::string first = memory.recordLesson(pId, "svg", "sombra",
                                                  "nao usar sombra em texto", "teste");
    const std::string second = memory.recordLesson(pId, "svg", "sombra",
                                                   "revisar sombra em icones", "teste");
    CHECK(!first.empty() && !second.empty());

    MemoryUsageRecord usage;
    usage.scopeId = pId;
    usage.runId = run;
    usage.nodeId = node;
    usage.calls = 1;
    usage.outcome = "success";
    CHECK(memory.recordUsage(usage));

    std::vector<MemoryHitRef> hits;
    const std::string text = memory.searchContext(pId, "sombra", 5, {"svg"}, &hits);
    CHECK(hits.size() == 2);
    CHECK(text.find("[MEMO:") != std::string::npos);
    CHECK(text.find("cite o ID [MEMO:<id>]") != std::string::npos);
    CHECK(memory.recordConsultedHits(pId, run, node, hits) == 2);

    // Busca apenas consulta; nada foi citado ainda.
    auto summary = memory.hitSummary(pId);
    CHECK(summary["consulted"] == 2);
    CHECK(summary["used"] == 0);
    CHECK(summary["citedFromSearch"] == 0);

    // Citar um resultado marca used; o id inexistente e contado e ignorado.
    int invalid = 0;
    CHECK(memory.markHitsUsed(pId, run, node, {hits[0].id, "citacao-inexistente"}, &invalid) == 1);
    CHECK(invalid == 1);
    summary = memory.hitSummary(pId);
    CHECK(summary["consulted"] == 2);
    CHECK(summary["used"] == 1);
    CHECK(summary["citedFromSearch"] == 1);
    CHECK(memory.usageSummary(pId)["invalidCitations"] == 1);

    // Reforco por resultado usa somente o hit citado.
    CHECK(memory.finishHits(pId, run, node, "success"));
    MemoryEdgeRecord citedEdge;
    MemoryEdgeRecord otherEdge;
    CHECK(memory.store(pId)->getEdge(scope, hits[0].id, citedEdge));
    CHECK(memory.store(pId)->getEdge(scope, hits[1].id, otherEdge));
    CHECK(citedEdge.successCount == 1);
    CHECK(otherEdge.successCount == 0);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_telemetry_records_without_knowledge_store) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryUsageRecord;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_memory_telemetry_only_" + stamp);
    const fs::path knowledgePath = root / ".arestrix" / "memory" / "memory.db";
    const fs::path telemetryPath = root / ".arestrix" / "telemetry" / "telemetry.db";
    const std::string pId = "telemetry-only-" + stamp;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configureTelemetry(pId, telemetryPath.string()));
    CHECK(!fs::exists(knowledgePath));

    MemoryUsageRecord usage;
    usage.scopeId = pId;
    usage.runId = "run-only";
    usage.nodeId = "node-only";
    usage.provider = "test";
    usage.model = "test";
    usage.totalTokens = 7;
    usage.outcome = "success";
    CHECK(memory.recordUsage(usage));
    CHECK(!memory.recordEpisode(pId, "run-only", "node-only", "item-1",
                                "agent_success", "ok").empty());

    CHECK(!fs::exists(knowledgePath));
    CHECK(memory.usageSummary(pId)["runs"] == 1);
    CHECK(fs::exists(telemetryPath));

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(artifact_validation_rules_resolve_size_pattern_and_hash) {
    namespace fs = std::filesystem;
    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_artifact_validation_" + stamp);
    fs::create_directories(root / "artefatos");
    const std::string content = "STATUS_OK\n" + std::string(600, 'x');
    {
        std::ofstream file(root / "artefatos" / "item-42.md", std::ios::binary);
        file << content;
    }
    const std::string pattern = (root / "artefatos" / "{itemId}.md").string();

    auto rule = [&](long long minBytes, const std::string& regex) {
        return taskforge::Json{{"targetPathPattern", pattern},
                               {"minSizeBytes", minBytes},
                               {"contentPattern", regex}};
    };

    taskforge::Json rules = taskforge::Json::array({rule(100, "STATUS_OK")});
    auto result = taskforge::rt::validateArtifacts(rules, "item-42");
    CHECK(result.hasRules);
    CHECK(result.ok);
    CHECK(result.score == 1.0);
    CHECK(result.rulesTotal == 1 && result.rulesPassed == 1);
    CHECK(result.validatorId == "artifact-rules");
    CHECK(!result.validatorVersion.empty());
    CHECK(result.artifactHash == taskforge::project::RunnerSecurity::sha256(content));
    CHECK(result.reasonsJson == "[]");
    CHECK(result.resolvedPaths.size() == 1);

    // A versao canonica nao depende da ordem em que as chaves foram escritas.
    taskforge::Json reordered = taskforge::Json::array({
        taskforge::Json{{"contentPattern", "STATUS_OK"},
                        {"minSizeBytes", 100},
                        {"targetPathPattern", pattern}}});
    const auto reorderedResult = taskforge::rt::validateArtifacts(reordered, "item-42");
    CHECK(reorderedResult.validatorVersion == result.validatorVersion);
    CHECK(reorderedResult.ok);

    // Arquivo ausente.
    const auto missing = taskforge::rt::validateArtifacts(rules, "nao-existe");
    CHECK(missing.hasRules);
    CHECK(!missing.ok);
    CHECK(missing.score == 0.0);
    CHECK(missing.artifactHash.empty());
    CHECK(!missing.reasons.empty());

    // Tamanho minimo.
    const auto tooSmall = taskforge::rt::validateArtifacts(
        taskforge::Json::array({rule(5000, "STATUS_OK")}), "item-42");
    CHECK(!tooSmall.ok);
    CHECK(tooSmall.score == 0.0);

    // Padrao ausente e padrao invalido.
    const auto noPattern = taskforge::rt::validateArtifacts(
        taskforge::Json::array({rule(100, "NAO_EXISTE")}), "item-42");
    CHECK(!noPattern.ok);
    const auto badRegex = taskforge::rt::validateArtifacts(
        taskforge::Json::array({rule(100, "[")}), "item-42");
    CHECK(!badRegex.ok);

    // Fracao de regras aprovadas.
    taskforge::Json twoRules = taskforge::Json::array({rule(100, "STATUS_OK"),
                                                       rule(5000, "STATUS_OK")});
    const auto partial = taskforge::rt::validateArtifacts(twoRules, "item-42");
    CHECK(!partial.ok);
    CHECK(partial.rulesTotal == 2 && partial.rulesPassed == 1);
    CHECK(partial.score == 0.5);

    // Vertice sem regras nao tem veredito.
    const auto empty = taskforge::rt::validateArtifacts(taskforge::Json::array(), "item-42");
    CHECK(!empty.hasRules);
    CHECK(!empty.ok);

    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_validated_reinforcement_uses_only_the_verdict) {
    using taskforge::memory::MemoryBriefInfo;
    using taskforge::memory::MemoryEdgeRecord;
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_validated_reinforcement_" + stamp);
    const std::string pId = "validated-" + stamp;
    const std::string scope = "project:" + pId;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, (root / "knowledge.db").string()));
    CHECK(memory.configureTelemetry(pId, (root / "telemetry.db").string()));
    auto* store = memory.store(pId);
    CHECK(store != nullptr);

    const std::string lessonId = memory.recordLesson(pId, "dominio", "gatilho", "regra", "teste");
    CHECK(!lessonId.empty());

    auto utilityOf = [&]() {
        MemoryEdgeRecord edge;
        CHECK(store->getEdge(scope, lessonId, edge));
        return edge.utility;
    };
    auto episodeFor = [&](const std::string& runId, const std::string& nodeId,
                          const std::string& inputHash) {
        MemoryEpisodeRecord episode;
        episode.runId = runId;
        episode.nodeId = nodeId;
        episode.kind = "agent_success";
        episode.content = "ok";
        episode.taskType = "validated_task";
        episode.outcome = "success";
        episode.inputHash = inputHash;
        return memory.recordEpisode(pId, episode);
    };
    auto markUsedFromBrief = [&](const std::string& runId, const std::string& nodeId) {
        MemoryBriefInfo info;
        info.lessonIds.push_back(lessonId);
        CHECK(memory.recordBriefHits(pId, runId, nodeId, info));
        CHECK(memory.markHitsUsed(pId, runId, nodeId, {lessonId}) == 1);
    };

    // Run 1: sucesso sem veredito nao altera a utilidade; so last_used.
    CHECK(!episodeFor("run-1", "agent", "hash-1").empty());
    markUsedFromBrief("run-1", "agent");
    CHECK(memory.finishHits(pId, "run-1", "agent", "success", false));
    CHECK(utilityOf() == 0.5);
    {
        MemoryEdgeRecord edge;
        CHECK(store->getEdge(scope, lessonId, edge));
        CHECK(!edge.lastUsed.empty());
        CHECK(edge.successCount == 0);
    }

    // Veredito aprovado reforca.
    MemoryValidationRecord approval;
    approval.episodeId = memory.episodeIdFor(pId, "run-1", "agent");
    CHECK(!approval.episodeId.empty());
    approval.runId = "run-1";
    approval.nodeId = "agent";
    approval.validatorId = "artifact-rules";
    approval.validatorVersion = "v1";
    approval.ok = true;
    approval.score = 1.0;
    CHECK(!memory.recordValidation(pId, approval, true).empty());
    CHECK(std::abs(utilityOf() - 0.52) < 1e-9);

    // Run 2: reprovacao reduz a utilidade.
    CHECK(!episodeFor("run-2", "agent", "hash-2").empty());
    markUsedFromBrief("run-2", "agent");
    CHECK(memory.finishHits(pId, "run-2", "agent", "success", false));
    MemoryValidationRecord rejection;
    rejection.episodeId = memory.episodeIdFor(pId, "run-2", "agent");
    rejection.runId = "run-2";
    rejection.nodeId = "agent";
    rejection.validatorId = "artifact-rules";
    rejection.validatorVersion = "v1";
    rejection.ok = false;
    rejection.score = 0.0;
    CHECK(!memory.recordValidation(pId, rejection, true).empty());
    CHECK(std::abs(utilityOf() - 0.47) < 1e-9);

    // Run 3: sem veredito a utilidade continua igual.
    CHECK(!episodeFor("run-3", "agent", "hash-3").empty());
    markUsedFromBrief("run-3", "agent");
    CHECK(memory.finishHits(pId, "run-3", "agent", "success", false));
    CHECK(std::abs(utilityOf() - 0.47) < 1e-9);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_playbook_gate_demotes_on_two_rejections) {
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_gate_demote_" + stamp);
    const std::string pId = "gate-demote-" + stamp;
    const std::string scope = "project:" + pId;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, (root / "knowledge.db").string()));
    CHECK(memory.configureTelemetry(pId, (root / "telemetry.db").string()));
    auto* store = memory.store(pId);
    CHECK(store != nullptr);

    const std::string active = store->recordPlaybook(
        scope, "demote_task", "Active playbook",
        taskforge::Json::array({taskforge::Json{{"tool", "read"}}}),
        taskforge::Json::object(), 0.8, "active", "seed",
        taskforge::Json::array(), 3, 0);
    CHECK(!active.empty());
    CHECK(memory.listPlaybooks(pId, "demote_task", "active", 10).size() == 1);

    auto reject = [&](const std::string& runId) {
        MemoryEpisodeRecord episode;
        episode.runId = runId;
        episode.nodeId = "agent";
        episode.kind = "agent_success";
        episode.content = "ok";
        episode.taskType = "demote_task";
        episode.outcome = "success";
        episode.inputHash = runId;
        episode.toolCalls = taskforge::Json::array({taskforge::Json{{"name", "read"}}});
        const std::string episodeId = memory.recordEpisode(pId, episode);
        CHECK(!episodeId.empty());
        MemoryValidationRecord validation;
        validation.episodeId = episodeId;
        validation.runId = runId;
        validation.nodeId = "agent";
        validation.validatorId = "artifact-rules";
        validation.validatorVersion = "v1";
        validation.ok = false;
        validation.score = 0.0;
        CHECK(!memory.recordValidation(pId, validation).empty());
    };

    reject("demote-1");
    CHECK(memory.listPlaybooks(pId, "demote_task", "active", 10).size() == 1);
    reject("demote-2");
    CHECK(memory.listPlaybooks(pId, "demote_task", "active", 10).size() == 0);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_validation_links_episode_and_is_idempotent) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_memory_validation_" + stamp);
    const fs::path knowledgePath = root / ".arestrix" / "memory" / "memory.db";
    const fs::path telemetryPath = root / ".arestrix" / "telemetry" / "telemetry.db";
    const std::string pId = "validation-" + stamp;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, knowledgePath.string()));
    CHECK(memory.configureTelemetry(pId, telemetryPath.string()));
    const std::string episodeId = memory.recordEpisode(pId, "run-validation", "node-validation",
                                                       "pipeline", "agent_success", "ok");
    CHECK(!episodeId.empty());

    MemoryValidationRecord validation;
    validation.episodeId = episodeId;
    validation.runId = "run-validation";
    validation.nodeId = "node-validation";
    validation.validatorId = "validator.svg";
    validation.validatorVersion = "1";
    validation.ok = true;
    validation.score = 0.75;
    validation.reasonsJson = "[\"viewBox ok\"]";
    validation.artifactHash = "abc123";
    const std::string validationId = memory.recordValidation(pId, validation);
    CHECK(!validationId.empty());

    auto validations = memory.listValidations(pId, episodeId);
    CHECK(validations.size() == 1);
    CHECK(validations[0].id == validationId);
    CHECK(validations[0].ok);
    CHECK(validations[0].score == 0.75);
    CHECK(validations[0].validatorId == "validator.svg");

    // Mesmo validador e versao: upsert, sem duplicar.
    validation.ok = false;
    validation.score = 0.25;
    validation.reasonsJson = "[\"viewBox invalido\"]";
    CHECK(memory.recordValidation(pId, validation) == validationId);
    validations = memory.listValidations(pId, episodeId);
    CHECK(validations.size() == 1);
    CHECK(!validations[0].ok);
    CHECK(validations[0].score == 0.25);

    // Outro validador: uma segunda linha.
    validation.validatorId = "validator.audit";
    validation.ok = true;
    CHECK(!memory.recordValidation(pId, validation).empty());
    CHECK(memory.listValidations(pId, episodeId).size() == 2);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_database_guard_prunes_telemetry_on_shutdown_using_manifest) {
    using taskforge::project::MemoryDatabaseGuard;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryUsageRecord;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_mem_retention_" + stamp);
    fs::create_directories(root / ".arestrix" / "memory");
    fs::create_directories(root / "storage");
    const std::string pId = "retention-shutdown-test";
    const fs::path dbPath = root / ".arestrix" / "memory" / "memory.db";
    const fs::path telemetryPath = root / ".arestrix" / "telemetry" / "telemetry.db";

    {
        std::ofstream manifest(root / "arestrix.project.json");
        manifest << taskforge::Json{{"projectId", pId},
                                    {"globalDefaults", taskforge::Json{{"memory", taskforge::Json{{"retentionDays", 1}}}}}}
                        .dump(2);
    }

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, dbPath.string()));
    CHECK(memory.configureTelemetry(pId, telemetryPath.string()));
    CHECK(!memory.recordEpisode(pId, "run-old", "node", "pipeline", "test", "episodio antigo").empty());
    taskforge::memory::MemoryBriefInfo brief;
    brief.lessonIds = {"mem-old"};
    CHECK(memory.recordBriefHits(pId, "run-old", "node", brief));
    MemoryUsageRecord usage;
    usage.scopeId = pId;
    usage.runId = "run-old";
    usage.nodeId = "node";
    usage.provider = "test";
    usage.model = "test";
    usage.totalTokens = 10;
    usage.outcome = "success";
    CHECK(memory.recordUsage(usage));
    memory.closeProject(pId);

    sqlite3* raw = nullptr;
    CHECK(sqlite3_open_v2(telemetryPath.string().c_str(), &raw, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK);
    CHECK(sqlite3_exec(raw,
        "UPDATE memory_episode SET created_at='2000-01-01T00:00:00Z';"
        "UPDATE memory_hit SET created_at='2000-01-01T00:00:00Z';"
        "UPDATE memory_usage SET created_at='2000-01-01T00:00:00Z';",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(raw);

    std::string error;
    CHECK(MemoryDatabaseGuard::applyRetentionOnShutdown(root, pId, error));
    CHECK(error.empty());
    CHECK(memory.usageSummary(pId)["runs"] == 0);
    CHECK(memory.hitSummary(pId)["hits"] == 0);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(runtime_current_run_id_prefers_environment) {
    const std::string old = taskforge::platform::getEnv("ARESTRIX_RUN_ID");
    taskforge::platform::setProcessEnv("ARESTRIX_RUN_ID", "run-pipeline-xyz");
    CHECK(taskforge::rt::currentRunId("fallback-node") == "run-pipeline-xyz");
    taskforge::platform::setProcessEnv("ARESTRIX_RUN_ID", "");
    CHECK(taskforge::rt::currentRunId("fallback-node") == "fallback-node");
    taskforge::platform::setProcessEnv("ARESTRIX_RUN_ID", old);
}

TEST(memory_hit_unique_key_upserts_instead_of_duplicating) {
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryHitRef;
    MemoryStore store(":memory:");
    std::string error;
    CHECK(store.open(error));
    CHECK(store.ensureScope("project:hit-unique", "project", "", "hit-unique"));

    CHECK(store.recordHit("project:hit-unique", "run-1", "node-a", "mem-1", "lesson", true, false));
    CHECK(store.recordHit("project:hit-unique", "run-1", "node-a", "mem-1", "lesson", false, true));
    auto summary = store.hitSummary("project:hit-unique");
    CHECK(summary["hits"] == 1);
    CHECK(summary["injected"] == 1);
    CHECK(summary["used"] == 1);

    CHECK(store.recordConsultedHits("project:hit-unique", "run-2", "node-b",
                                    {MemoryHitRef{"mem-2", "fact"}}) == 1);
    CHECK(store.recordConsultedHits("project:hit-unique", "run-2", "node-b",
                                    {MemoryHitRef{"mem-2", "fact"}}) == 1);
    summary = store.hitSummary("project:hit-unique");
    CHECK(summary["hits"] == 2);
    CHECK(summary["consulted"] == 1);

    store.close();
}

TEST(memory_hit_unique_migration_deduplicates_existing_rows) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-hit-migration");
    const fs::path db = dir / "memory.db";
    {
        MemoryStore store(db.string());
        std::string error;
        CHECK(store.open(error));
        CHECK(store.ensureScope("project:hit-migration", "project", "", "hit-migration"));
        store.close();
    }

    sqlite3* raw = nullptr;
    CHECK(sqlite3_open_v2(db.string().c_str(), &raw, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK);
    CHECK(sqlite3_exec(raw,
        "DROP INDEX IF EXISTS idx_memory_hit_unique;"
        "INSERT INTO memory_hit(id,scope_id,run_id,node_id,memory_id,kind,injected,used,outcome,created_at) "
        "VALUES('h1','project:hit-migration','r','n','m','lesson',1,0,'','2026-01-01T00:00:00Z');"
        "INSERT INTO memory_hit(id,scope_id,run_id,node_id,memory_id,kind,injected,used,outcome,created_at) "
        "VALUES('h2','project:hit-migration','r','n','m','lesson',0,1,'success','2026-01-02T00:00:00Z');",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(raw);

    {
        MemoryStore store(db.string());
        std::string error;
        CHECK(store.open(error));
        auto summary = store.hitSummary("project:hit-migration");
        CHECK(summary["hits"] == 1);
        CHECK(summary["used"] == 1);
        CHECK(summary["injected"] == 1);
        CHECK(store.recordHit("project:hit-migration", "r", "n", "m", "lesson", true, false));
        summary = store.hitSummary("project:hit-migration");
        CHECK(summary["hits"] == 1);
        store.close();
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_schema_migrates_previous_version_database) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-old-schema");
    const fs::path db = dir / "memory.db";
    const std::string scope = "project:old-schema";

    sqlite3* raw = nullptr;
    CHECK(sqlite3_open_v2(db.string().c_str(), &raw, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) == SQLITE_OK);
    CHECK(sqlite3_exec(raw,
        "CREATE TABLE memory_usage ("
        " id TEXT PRIMARY KEY, scope_id TEXT NOT NULL, run_id TEXT, node_id TEXT, provider TEXT, model TEXT,"
        " prompt_tokens INTEGER NOT NULL DEFAULT 0, completion_tokens INTEGER NOT NULL DEFAULT 0,"
        " total_tokens INTEGER NOT NULL DEFAULT 0, calls INTEGER NOT NULL DEFAULT 0,"
        " latency_ms INTEGER NOT NULL DEFAULT 0, memory_context_chars INTEGER NOT NULL DEFAULT 0,"
        " memory_enabled INTEGER NOT NULL DEFAULT 0, created_at TEXT NOT NULL);"
        "CREATE TABLE memory_hit ("
        " id TEXT PRIMARY KEY, scope_id TEXT NOT NULL, run_id TEXT, node_id TEXT, memory_id TEXT NOT NULL,"
        " kind TEXT NOT NULL, injected INTEGER NOT NULL DEFAULT 0, used INTEGER NOT NULL DEFAULT 0,"
        " outcome TEXT NOT NULL DEFAULT '', created_at TEXT NOT NULL);"
        "CREATE TABLE memory_episode ("
        " id TEXT PRIMARY KEY, scope_id TEXT NOT NULL, run_id TEXT NOT NULL, node_id TEXT, item_id TEXT,"
        " kind TEXT NOT NULL, content TEXT NOT NULL, sanitized INTEGER NOT NULL DEFAULT 1,"
        " created_at TEXT NOT NULL, metadata TEXT NOT NULL DEFAULT '{}');"
        "INSERT INTO memory_usage(id,scope_id,run_id,node_id,provider,model,total_tokens,created_at)"
        " VALUES('u1','project:old-schema','r','n','p','m',10,'2026-01-01T00:00:00Z');"
        "INSERT INTO memory_hit(id,scope_id,run_id,node_id,memory_id,kind,injected,used,outcome,created_at)"
        " VALUES('h1','project:old-schema','r','n','mem','lesson',1,0,'','2026-01-01T00:00:00Z');"
        "INSERT INTO memory_hit(id,scope_id,run_id,node_id,memory_id,kind,injected,used,outcome,created_at)"
        " VALUES('h2','project:old-schema','r','n','mem','lesson',0,1,'success','2026-01-02T00:00:00Z');"
        "INSERT INTO memory_episode(id,scope_id,run_id,node_id,item_id,kind,content,created_at,metadata)"
        " VALUES('old-ep','project:old-schema','r','n','pipeline','agent_success','ok','2026-01-01T00:00:00Z','{}');",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(raw);

    {
        MemoryStore store(db.string());
        std::string error;
        CHECK(store.open(error));
        auto usage = store.usageSummary(scope);
        CHECK(usage["runs"] == 1);
        CHECK(usage["totalTokens"] == 10);
        CHECK(usage["retries"] == 0);
        auto hits = store.hitSummary(scope);
        CHECK(hits["hits"] == 1);
        CHECK(hits["injected"] == 1);
        CHECK(hits["used"] == 1);
        CHECK(store.recordHit(scope, "r", "n", "mem", "lesson", true, false));
        CHECK(store.hitSummary(scope)["hits"] == 1);
        auto oldEpisode = store.getEpisode(scope, "old-ep");
        CHECK(oldEpisode.value("id", std::string()) == "old-ep");
        CHECK(oldEpisode.value("taskType", std::string()).empty());
        CHECK(oldEpisode["toolCalls"].is_array() && oldEpisode["toolCalls"].empty());
        store.close();
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_l2_schema_and_enriched_episode) {
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-l2-episode");
    const fs::path dbPath = dir / "memory.db";
    const std::string scope = "project:l2-episode";

    {
        MemoryStore store(dbPath.string());
        std::string error;
        CHECK(store.open(error));
        CHECK(store.ensureScope(scope, "project", "", "l2-episode"));

        MemoryEpisodeRecord episode;
        episode.scopeId = scope;
        episode.runId = "run-l2";
        episode.nodeId = "agent-l2";
        episode.itemId = "pipeline";
        episode.kind = "agent_success";
        episode.content = "agent completed";
        episode.taskType = "svg_typography";
        episode.outcome = "success";
        episode.errorClass = "";
        episode.inputHash = "hash-123";
        episode.toolCalls = taskforge::Json::array({
            taskforge::Json{{"name", "read"}, {"ok", true}},
            taskforge::Json{{"name", "write"}, {"ok", true}}});
        episode.filesTouched = taskforge::Json::array({taskforge::Json("workspace/scene.svg")});
        episode.artifacts = taskforge::Json::array({taskforge::Json("exports/scene.svg")});
        episode.evidence = taskforge::Json::array({taskforge::Json{{"kind", "artifact"}, {"ok", true}}});
        episode.successSignals = taskforge::Json{{"outputNonEmpty", true}, {"success", true}};
        episode.metadata = taskforge::Json{{"domain", "svg"}, {"note", "api_key=sk-proj-" + std::string(40, 'x')}};

        const std::string id = store.recordEpisode(episode);
        CHECK(!id.empty());
        auto saved = store.getEpisode(scope, id);
        CHECK(saved.value("id", std::string()) == id);
        CHECK(saved.value("taskType", std::string()) == "svg_typography");
        CHECK(saved.value("outcome", std::string()) == "success");
        CHECK(saved["toolCalls"].size() == 2);
        CHECK(saved["filesTouched"].size() == 1);
        CHECK(saved["artifacts"].size() == 1);
        CHECK(saved["evidence"].size() == 1);
        CHECK(saved["successSignals"].value("outputNonEmpty", false));
        CHECK(saved["redactions"].get<long long>() > 0);
        CHECK(saved.dump().find("sk-proj-") == std::string::npos);
        store.close();
    }

    sqlite3* raw = nullptr;
    CHECK(sqlite3_open_v2(dbPath.string().c_str(), &raw, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK);
    const char* tables[] = {"memory_proposal", "memory_embedding", "memory_playbook", "memory_alias"};
    for (const char* table : tables) {
        sqlite3_stmt* st = nullptr;
        CHECK(sqlite3_prepare_v2(raw,
            "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?;", -1, &st, nullptr) == SQLITE_OK);
        sqlite3_bind_text(st, 1, table, -1, SQLITE_TRANSIENT);
        CHECK(sqlite3_step(st) == SQLITE_ROW);
        sqlite3_finalize(st);
    }
    {
        sqlite3_stmt* st = nullptr;
        CHECK(sqlite3_prepare_v2(raw,
            "SELECT COUNT(*) FROM pragma_table_info('memory_embedding') WHERE name='domain';",
            -1, &st, nullptr) == SQLITE_OK);
        CHECK(sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int(st, 0) == 1);
        sqlite3_finalize(st);
    }
    sqlite3_close(raw);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_extractor_generates_proposals_and_promotes) {
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryExtractor;
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-extractor");
    const fs::path dbPath = dir / "memory.db";
    const std::string scope = "project:extractor";

    {
        MemoryStore store(dbPath.string());
        std::string error;
        CHECK(store.open(error));
        CHECK(store.ensureScope(scope, "project", "", "extractor"));

        MemoryEpisodeRecord success;
        success.scopeId = scope;
        success.runId = "run-extract";
        success.nodeId = "agent-extract";
        success.kind = "agent_success";
        success.content = "agent completed";
        success.taskType = "svg_typography";
        success.outcome = "success";
        success.toolCalls = taskforge::Json::array({
            taskforge::Json{{"name", "read"}, {"ok", true}},
            taskforge::Json{{"name", "write"}, {"ok", true}}});
        success.filesTouched = taskforge::Json::array({taskforge::Json("workspace/scene.svg")});
        success.artifacts = taskforge::Json::array({taskforge::Json("exports/scene.svg")});
        success.successSignals = taskforge::Json{{"outputNonEmpty", true}, {"success", true}};
        const std::string successId = store.recordEpisode(success);
        CHECK(!successId.empty());
        CHECK(MemoryExtractor::extractAndStore(store, scope, successId) > 0);
        auto pending = store.listProposals(scope, "pending", 100);
        CHECK(!pending.empty());
        const size_t pendingCount = pending.size();
        CHECK(MemoryExtractor::extractAndStore(store, scope, successId) > 0);
        CHECK(store.listProposals(scope, "pending", 100).size() == pendingCount);

        std::string factId;
        std::string playbookId;
        std::string entityId;
        for (const auto& proposal : pending) {
            if (proposal.kind == "fact" && factId.empty()) {
                const auto payload = taskforge::jsonutil::parse(proposal.payloadJson);
                if (payload.value("predicate", std::string()) == "USES_TOOL" &&
                    payload.value("object", std::string()) == "read") {
                    factId = proposal.id;
                }
            }
            if (proposal.kind == "playbook" && playbookId.empty()) playbookId = proposal.id;
            if (proposal.kind == "entity" && entityId.empty()) entityId = proposal.id;
        }
        CHECK(!factId.empty() && !playbookId.empty() && !entityId.empty());

        std::string promoted;
        std::string promoteError;
        CHECK(store.promoteProposal(scope, factId, "test", promoteError, &promoted));
        CHECK(!promoted.empty());
        const std::string factPromoted = promoted;
        CHECK(store.searchContext(scope, "svg_typography", 10).find("USES_TOOL") != std::string::npos);
        CHECK(store.promoteProposal(scope, playbookId, "test", promoteError, &promoted));
        CHECK(!promoted.empty());
        CHECK(store.promoteProposal(scope, entityId, "test", promoteError, &promoted));
        CHECK(!promoted.empty());

        std::string rejectError;
        std::string summaryId;
        for (const auto& proposal : pending) {
            if (proposal.kind == "summary") { summaryId = proposal.id; break; }
        }
        CHECK(!summaryId.empty());
        CHECK(store.rejectProposal(scope, summaryId, "test", "nao relevante", rejectError));
        CHECK(store.searchContext(scope, "svg_typography success", 10).empty());

        // Regerar e aceitar o mesmo fato nao duplica a aresta.
        taskforge::Json duplicateFact = taskforge::Json{
            {"subject", "svg_typography"}, {"predicate", "USES_TOOL"}, {"object", "read"}};
        taskforge::Json duplicateEvidence = taskforge::Json::array(
            {taskforge::Json{{"kind", "test"}, {"episodeId", successId}}});
        const std::string duplicateId = store.recordProposal(
            scope, "fact", duplicateFact, successId, duplicateEvidence, 0.9);
        CHECK(!duplicateId.empty());
        std::string duplicatePromoted;
        CHECK(store.promoteProposal(scope, duplicateId, "test", promoteError, &duplicatePromoted));
        CHECK(duplicatePromoted == factPromoted);

        MemoryEpisodeRecord failure;
        failure.scopeId = scope;
        failure.runId = "run-fail";
        failure.nodeId = "agent-fail";
        failure.kind = "agent_failure";
        failure.content = "agent failed";
        failure.taskType = "svg_typography";
        failure.outcome = "failure";
        failure.errorClass = "validation_error";
        const std::string failureId = store.recordEpisode(failure);
        CHECK(!failureId.empty());
        CHECK(MemoryExtractor::extractAndStore(store, scope, failureId) == 1);
        auto failureProposals = store.listProposals(scope, "pending", 100);
        std::string lessonId;
        for (const auto& proposal : failureProposals) {
            if (proposal.kind == "lesson") { lessonId = proposal.id; break; }
        }
        CHECK(!lessonId.empty());
        CHECK(store.promoteProposal(scope, lessonId, "test", promoteError, &promoted));
        CHECK(store.getLessons(scope, "svg_typography").size() >= 1);

        // Fato sem evidencia nao pode ser promovido.
        taskforge::Json noEvidence = taskforge::Json{{"subject", "a"}, {"predicate", "USES_TOOL"}, {"object", "b"}};
        const std::string unsafe = store.recordProposal(scope, "fact", noEvidence, "", taskforge::Json::array(), 0.5);
        CHECK(!unsafe.empty());
        std::string unsafeError;
        CHECK(!store.promoteProposal(scope, unsafe, "test", unsafeError));
        CHECK(unsafeError.find("evidencia") != std::string::npos);

        store.close();
    }

    sqlite3* raw = nullptr;
    CHECK(sqlite3_open_v2(dbPath.string().c_str(), &raw, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK);
    sqlite3_stmt* st = nullptr;
    CHECK(sqlite3_prepare_v2(raw, "SELECT COUNT(*) FROM memory_playbook WHERE scope_id=?;",
                             -1, &st, nullptr) == SQLITE_OK);
    sqlite3_bind_text(st, 1, scope.c_str(), -1, SQLITE_TRANSIENT);
    CHECK(sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int64(st, 0) >= 1);
    sqlite3_finalize(st);
    st = nullptr;
    CHECK(sqlite3_prepare_v2(raw, "SELECT COUNT(*) FROM memory_audit WHERE action='promote_proposal';",
                             -1, &st, nullptr) == SQLITE_OK);
    CHECK(sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int64(st, 0) >= 4);
    sqlite3_finalize(st);
    sqlite3_close(raw);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_embedding_defaults_use_embeddinggemma2) {
    using taskforge::memory::defaultEmbeddingConfig;
    using taskforge::memory::embeddingConfigFromJson;
    const auto config = defaultEmbeddingConfig();
    CHECK(config.model == "embeddinggemma-2");
    CHECK(config.dim == 768);
    CHECK(config.maxChars == 8000);
    CHECK(config.batchSize == 8);
    CHECK(!config.enabled);

    const auto parsed = embeddingConfigFromJson(taskforge::Json{
        {"embeddingModel", "custom-embed"},
        {"embeddingDimensions", 512},
        {"embeddingRevision", "rev-2026-10"},
        {"embeddingTruncateDim", 256},
        {"embeddingEnabled", true}});
    CHECK(parsed.model == "custom-embed");
    CHECK(parsed.dim == 512);
    CHECK(parsed.revision == "rev-2026-10");
    CHECK(parsed.truncateDim == 256);
    CHECK(parsed.enabled);
}

TEST(memory_vector_index_serialization_and_rrf) {
    using taskforge::memory::MemoryRanker;
    using taskforge::memory::MemorySearchCandidate;
    using taskforge::memory::MemoryVectorHit;
    using taskforge::memory::MemoryVectorIndex;

    const auto bytes = MemoryVectorIndex::serialize({1.0f, -2.5f, 0.0f});
    const auto values = MemoryVectorIndex::deserialize(bytes, 3);
    CHECK(values.size() == 3);
    CHECK(std::abs(values[0] - 1.0f) < 1e-6f);
    CHECK(std::abs(values[1] + 2.5f) < 1e-6f);
    CHECK(std::abs(values[2]) < 1e-6f);
    CHECK(MemoryVectorIndex::cosine({1, 0}, {1, 0}) > 0.999);
    CHECK(std::abs(MemoryVectorIndex::cosine({1, 0}, {0, 1})) < 1e-6);

    MemorySearchCandidate lexical;
    lexical.id = "mem-1";
    lexical.kind = "fact";
    lexical.text = "fontes --USES_TOOL--> contraste";
    lexical.confidence = 0.9;
    MemoryVectorHit vector;
    vector.objectType = "edge";
    vector.objectId = "mem-1";
    vector.text = lexical.text;
    vector.score = 0.95;
    const auto fused = MemoryRanker::fuse({lexical}, {vector}, 5);
    CHECK(fused.size() == 1);
    CHECK(fused[0].sources == "lexical+vector");
    CHECK(fused[0].score > 0.0);
}

TEST(memory_embedding_fingerprint_changes_with_parameters) {
    using taskforge::memory::EmbeddingConfig;
    using taskforge::memory::defaultEmbeddingConfig;
    using taskforge::memory::embeddingFingerprint;

    EmbeddingConfig base = defaultEmbeddingConfig();
    base.model = "embeddinggemma-2";
    base.dim = 768;
    base.baseUrl = "http://127.0.0.1:11434/v1";
    const std::string reference = embeddingFingerprint(base, 768);
    CHECK(reference.size() == 64);

    EmbeddingConfig modelChanged = base;
    modelChanged.model = "qwen3-embedding-4b";
    CHECK(embeddingFingerprint(modelChanged, 768) != reference);

    EmbeddingConfig dimChanged = base;
    dimChanged.dim = 512;
    CHECK(embeddingFingerprint(dimChanged, 512) != reference);

    EmbeddingConfig endpointChanged = base;
    endpointChanged.baseUrl = "http://127.0.0.1:8080/v1";
    CHECK(embeddingFingerprint(endpointChanged, 768) != reference);

    EmbeddingConfig revisionChanged = base;
    revisionChanged.revision = "rev-2026-10";
    CHECK(embeddingFingerprint(revisionChanged, 768) != reference);
    CHECK(embeddingFingerprint(revisionChanged, 768, "rev-2026-10") ==
          embeddingFingerprint(revisionChanged, 768));

    EmbeddingConfig truncateChanged = base;
    truncateChanged.truncateDim = 512;
    CHECK(embeddingFingerprint(truncateChanged, 768) != reference);

    EmbeddingConfig qwen = base;
    qwen.model = "qwen3-embedding-4b";
    CHECK(embeddingFingerprint(qwen, 768) !=
          embeddingFingerprint(base, 768));
}

TEST(memory_embedding_prefixes_and_mrl_vectors) {
    using taskforge::memory::embeddingDocumentPrefix;
    using taskforge::memory::embeddingQueryPrefix;
    using taskforge::memory::prepareEmbeddingVector;

    const std::string qwenQuery = embeddingQueryPrefix("qwen3-embedding-4b");
    CHECK(qwenQuery.find("Instruct: Given a task description") != std::string::npos);
    CHECK(qwenQuery.find("Query:") != std::string::npos);
    CHECK(embeddingDocumentPrefix("qwen3-embedding-4b").empty());
    CHECK(embeddingQueryPrefix("embeddinggemma-2") == "task: search result | query: ");
    CHECK(embeddingDocumentPrefix("embeddinggemma-2") == "title: none | text: ");
    CHECK(embeddingQueryPrefix("e5-large") == "query: ");
    CHECK(embeddingDocumentPrefix("e5-large") == "passage: ");

    auto norm = [](const std::vector<float>& values) {
        double total = 0.0;
        for (float value : values) total += static_cast<double>(value) * value;
        return std::sqrt(total);
    };

    std::vector<float> qwen(2560, 2.0f);
    int effective = 0;
    std::string error;
    CHECK(prepareEmbeddingVector("qwen3-embedding-4b", qwen, 512, 512, effective, error));
    CHECK(qwen.size() == 512);
    CHECK(effective == 512);
    CHECK(std::abs(norm(qwen) - 1.0) < 1e-6);

    std::vector<float> gemma(768, 3.0f);
    CHECK(prepareEmbeddingVector("embeddinggemma-2", gemma, 128, 128, effective, error));
    CHECK(gemma.size() == 128);
    CHECK(effective == 128);
    CHECK(std::abs(norm(gemma) - 1.0) < 1e-6);

    std::vector<float> invalidGemma(768, 1.0f);
    CHECK(!prepareEmbeddingVector("embeddinggemma-2", invalidGemma, 300, 300, effective, error));
    CHECK(!error.empty());
    std::vector<float> tooShort(2560, 1.0f);
    CHECK(!prepareEmbeddingVector("qwen3-embedding-4b", tooShort, 16, 16, effective, error));
    CHECK(!prepareEmbeddingVector("qwen3-embedding-4b", tooShort, 3000, 3000, effective, error));

    std::vector<float> nonFinite(8, 1.0f);
    nonFinite[3] = std::numeric_limits<float>::quiet_NaN();
    CHECK(!prepareEmbeddingVector("qwen3-embedding-4b", nonFinite, 8, 8, effective, error));
    std::vector<float> zero(768, 0.0f);
    CHECK(!prepareEmbeddingVector("embeddinggemma-2", zero, 128, 128, effective, error));

    std::vector<float> fullQwen(2560, 1.0f);
    CHECK(!prepareEmbeddingVector("qwen3-embedding-4b", fullQwen, 0, 768, effective, error));
    CHECK(prepareEmbeddingVector("qwen3-embedding-4b", fullQwen, 0, 0, effective, error));
    CHECK(effective == 2560);
}

TEST(memory_embedding_status_tracks_fingerprint) {
    using taskforge::memory::EmbeddingConfig;
    using taskforge::memory::MemoryService;
    using taskforge::memory::defaultEmbeddingConfig;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_embedding_status_" + stamp);
    const std::string pId = "embedding-status-" + stamp;
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, (root / "memory.db").string()));
    CHECK(!memory.recordLesson(pId, "svg_typography", "teste",
                               "fonte precisa de contraste minimo").empty());

    EmbeddingConfig config = defaultEmbeddingConfig();
    config.enabled = true;
    config.model = "test-topic";
    config.dim = 3;
    config.baseUrl = "http://127.0.0.1:11434/v1";
    memory.configureEmbeddings(pId, config);
    auto provider = std::make_shared<TopicTestEmbeddingProvider>();
    memory.setEmbeddingProvider(pId, provider);

    auto before = memory.embeddingStatus(pId);
    CHECK(before.value("state", std::string()) == "stale");
    CHECK(before.value("indexed", 1LL) == 0);
    CHECK(before.value("candidates", 0LL) >= 1);
    CHECK(!before.value("fingerprint", std::string()).empty());

    std::string error;
    auto indexed = memory.reindexEmbeddings(pId, true, error);
    CHECK(error.empty());
    CHECK(indexed.value("ok", false));
    auto ready = memory.embeddingStatus(pId);
    CHECK(ready.value("state", std::string()) == "ready");
    CHECK(ready.value("indexed", 0LL) >= 1);
    CHECK(ready.value("stale", true) == false);

    EmbeddingConfig changed = config;
    changed.model = "test-topic-2";
    memory.configureEmbeddings(pId, changed);
    memory.setEmbeddingProvider(pId, provider);
    auto stale = memory.embeddingStatus(pId);
    CHECK(stale.value("state", std::string()) == "stale");
    CHECK(stale.value("indexed", 1LL) == 0);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_service_hybrid_search_and_reindex) {
    using taskforge::memory::EmbeddingConfig;
    using taskforge::memory::MemoryService;
    using taskforge::memory::defaultEmbeddingConfig;

    const fs::path dir = makeTempDir("memory-hybrid");
    const fs::path db = dir / "memory.db";
    const std::string pId = "memory-hybrid-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, db.string()));

    EmbeddingConfig config = defaultEmbeddingConfig();
    config.enabled = true;
    config.provider = "local";
    config.model = "test-topic-3";
    config.dim = 3;
    config.baseUrl = "http://127.0.0.1:1/v1";
    config.batchSize = 4;
    CHECK(memory.configureEmbeddings(pId, config));
    auto provider = std::make_shared<TopicTestEmbeddingProvider>();
    memory.setEmbeddingProvider(pId, provider);

    const std::string designLesson = memory.recordLesson(
        pId, "design", "manual", "fontes precisam de contraste minimo", "seed");
    const std::string networkLesson = memory.recordLesson(
        pId, "rede", "manual", "erro de rede deve ser repetido", "seed");
    CHECK(!designLesson.empty() && !networkLesson.empty());

    // C4: a busca nao indexa; a indexacao e explicita.
    std::string indexError;
    auto initialIndex = memory.reindexEmbeddings(pId, true, indexError);
    CHECK(indexError.empty());
    CHECK(initialIndex["ok"] == taskforge::Json(true));

    // "legibilidade" nao existe no texto lexical da licao; so o vetor liga os dois.
    std::vector<taskforge::memory::MemoryHitRef> hits;
    std::string result = memory.searchContext(pId, "legibilidade", 5, {}, &hits);
    CHECK(result.find("fontes precisam de contraste minimo") != std::string::npos);
    CHECK(result.find("[LICAO]") != std::string::npos);
    CHECK(!hits.empty());

    // Filtro de dominio vale tambem para candidatos vetoriais.
    result = memory.searchContext(pId, "legibilidade", 5, {"rede"});
    CHECK(result.find("fontes precisam de contraste minimo") == std::string::npos);

    // Reabre o projeto para provar que o indice persiste no SQLite.
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, db.string()));
    memory.configureEmbeddings(pId, config);
    memory.setEmbeddingProvider(pId, provider);

    // Sem embeddings, a busca lexical continua funcionando e nao chama o provider.
    const int callsBeforeDisabled = provider->calls;
    EmbeddingConfig disabled = config;
    disabled.enabled = false;
    memory.configureEmbeddings(pId, disabled);
    memory.setEmbeddingProvider(pId, provider);
    result = memory.searchContext(pId, "fontes", 5, {});
    CHECK(result.find("fontes precisam de contraste minimo") != std::string::npos);
    CHECK(provider->calls == callsBeforeDisabled);

    // Reindexacao completa e idempotente.
    memory.configureEmbeddings(pId, config);
    memory.setEmbeddingProvider(pId, provider);
    auto first = memory.reindexEmbeddings(pId, true, indexError);
    CHECK(indexError.empty());
    CHECK(first["ok"] == taskforge::Json(true));
    CHECK(first["indexed"].get<long long>() >= 2);
    auto second = memory.reindexEmbeddings(pId, false, indexError);
    CHECK(indexError.empty());
    CHECK(second["indexed"].get<long long>() == 0);
    CHECK(second["skipped"].get<long long>() >= 2);

    auto status = memory.embeddingStatus(pId);
    CHECK(status["active"] == taskforge::Json(true));
    CHECK(status["indexed"].get<long long>() >= 2);

    // Um fato/aresta entra no bloco de fatos relevantes do brief.
    auto* store = memory.store(pId);
    const std::string scope = "project:" + pId;
    const std::string rootNode = store->ensureNode(scope, "node-hybrid-root-2", "project", "Projeto");
    const std::string fontNode = store->ensureNode(scope, "node-hybrid-font", "entity", "Fontes");
    CHECK(!rootNode.empty() && !fontNode.empty());
    taskforge::Json edgeMetadata = taskforge::Json{{"domain", "design"}};
    CHECK(!store->recordEdge(scope, rootNode, fontNode, "USES", taskforge::Json(),
                             "2020-01-01T00:00:00Z", "", 0.9, "active", "test", "", edgeMetadata).empty());

    // C4: indexa o novo fato antes do brief.
    CHECK(memory.reindexEmbeddings(pId, true, indexError)["ok"] == taskforge::Json(true));
    CHECK(indexError.empty());

    taskforge::memory::MemoryBriefInfo info;
    const std::string brief = memory.buildBrief(pId, "pipeline", {"design"}, {}, 2000, true, false, &info);
    CHECK(brief.find("[FATO]") != std::string::npos);
    CHECK(brief.find("FATOS RELEVANTES") != std::string::npos);
    CHECK(!info.factIds.empty());

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_hybrid_latency_benchmark) {
    using taskforge::memory::EmbeddingConfig;
    using taskforge::memory::MemoryService;
    using taskforge::memory::defaultEmbeddingConfig;

    const fs::path dir = makeTempDir("memory-hybrid-bench");
    const fs::path db = dir / "memory.db";
    const std::string pId = "memory-hybrid-bench";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, db.string()));

    EmbeddingConfig config = defaultEmbeddingConfig();
    config.enabled = true;
    config.provider = "local";
    config.model = "test-topic-3";
    config.dim = 3;
    config.baseUrl = "http://127.0.0.1:1/v1";
    config.batchSize = 16;
    memory.configureEmbeddings(pId, config);
    auto provider = std::make_shared<TopicTestEmbeddingProvider>();
    memory.setEmbeddingProvider(pId, provider);

    for (int i = 0; i < 120; ++i) {
        const std::string domain = (i % 2 == 0) ? "design" : "rede";
        const std::string rule = (i % 2 == 0)
            ? "fontes e contraste para legibilidade " + std::to_string(i)
            : "erro de rede deve ser repetido " + std::to_string(i);
        CHECK(!memory.recordLesson(pId, domain, "bench", rule, "bench").empty());
    }

    auto p95 = [](std::vector<double> samples) {
        if (samples.empty()) return 0.0;
        std::sort(samples.begin(), samples.end());
        size_t index = static_cast<size_t>(samples.size() * 95 / 100);
        if (index >= samples.size()) index = samples.size() - 1;
        return samples[index];
    };
    auto measure = [&](const std::string& query) {
        std::vector<double> samples;
        for (int i = 0; i < 60; ++i) {
            const auto start = std::chrono::steady_clock::now();
            (void)memory.searchContext(pId, query, 5, {});
            const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - start).count();
            samples.push_back(static_cast<double>(elapsed) / 1000.0);
        }
        return p95(std::move(samples));
    };

    EmbeddingConfig disabled = config;
    disabled.enabled = false;
    memory.configureEmbeddings(pId, disabled);
    memory.setEmbeddingProvider(pId, provider);
    const double lexicalP95 = measure("fontes");

    memory.configureEmbeddings(pId, config);
    memory.setEmbeddingProvider(pId, provider);
    std::string indexError;
    auto indexed = memory.reindexEmbeddings(pId, true, indexError);
    CHECK(indexError.empty());
    CHECK(indexed["indexed"].get<long long>() >= 120);
    const double hybridP95 = measure("legibilidade");
    std::cout << "  [benchmark] lexical p95=" << lexicalP95
              << "ms hybrid p95=" << hybridP95 << "ms (120 licoes)\n";
    // A instrumentacao do TSan altera os tempos absolutos; os limites valem no build normal.
    if (taskforge::platform::getEnv("TSAN_OPTIONS").empty()) {
        CHECK(lexicalP95 < 100.0);
        CHECK(hybridP95 < 100.0);
    }

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_consolidator_dedup_conflicts_decay_and_generalize) {
    using taskforge::memory::ConsolidationOptions;
    using taskforge::memory::ConsolidationReport;
    using taskforge::memory::MemoryConsolidator;
    using taskforge::memory::MemoryStore;

    const fs::path dir = makeTempDir("memory-consolidator");
    const fs::path dbPath = dir / "memory.db";
    const std::string scope = "project:consolidator";
    MemoryStore store(dbPath.string());
    std::string error;
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "consolidator"));

    // Aliases: mesmo nome normalizado resolve para o mesmo node.
    const std::string library = store.resolveNode(scope, "Biblioteca", "entity");
    CHECK(!library.empty());
    CHECK(store.resolveNode(scope, "biblioteca", "entity") == library);
    CHECK(store.nodeByAlias(scope, "BIBLIOTECA") == library);

    const std::string designA = store.recordLesson(scope, "design", "manual",
        "Use contraste mínimo em textos pequenos", "seed");
    const std::string designB = store.recordLesson(scope, "design", "manual",
        "Use contraste minimo em textos pequenos", "seed");
    CHECK(!designA.empty() && !designB.empty());

    const std::string root = store.ensureNode(scope, "node-c-root", "project", "Projeto");
    const std::string fontsA = store.ensureNode(scope, "node-c-font-a", "entity", "Fontes");
    const std::string fontsB = store.ensureNode(scope, "node-c-font-b", "entity", "fontes");
    CHECK(!root.empty() && !fontsA.empty() && !fontsB.empty());
    taskforge::Json designMeta = taskforge::Json{{"domain", "design"}};
    CHECK(!store.recordEdge(scope, root, fontsA, "USES", taskforge::Json(), "", "",
                            0.8, "active", "test", "", designMeta).empty());
    CHECK(!store.recordEdge(scope, root, fontsB, "USES", taskforge::Json(), "", "",
                            0.6, "active", "test", "", designMeta).empty());

    const std::string root2 = store.ensureNode(scope, "node-c-root2", "project", "Projeto 2");
    const std::string arial = store.ensureNode(scope, "node-c-arial", "entity", "Arial");
    const std::string helvetica = store.ensureNode(scope, "node-c-helvetica", "entity", "Helvetica");
    CHECK(!store.recordEdge(scope, root2, arial, "USES_FONT", taskforge::Json(), "", "",
                            0.9, "active", "test", "", designMeta).empty());
    CHECK(!store.recordEdge(scope, root2, helvetica, "USES_FONT", taskforge::Json(), "", "",
                            0.7, "active", "test", "", designMeta).empty());

    const std::string oldNode = store.ensureNode(scope, "node-c-old", "entity", "Fato Expirado");
    const std::string expiredEdge = store.recordEdge(scope, root, oldNode, "OLD_FACT",
        taskforge::Json(), "2020-01-01T00:00:00Z", "2020-01-02T00:00:00Z",
        0.5, "active", "test", "", designMeta);
    CHECK(!expiredEdge.empty());

    const std::string rareNode = store.ensureNode(scope, "node-c-rare", "entity", "Recurso Raro");
    const std::string rareEdge = store.recordEdge(scope, root, rareNode, "RARE",
        taskforge::Json(), "", "", 0.8, "active", "test", "", designMeta);
    CHECK(!rareEdge.empty());
    taskforge::memory::MemoryEdgeRecord rareRecord;
    CHECK(store.getEdge(scope, rareEdge, rareRecord));
    CHECK(store.updateEdgeState(scope, rareEdge, "active", rareRecord.supersededBy,
                                rareRecord.confidence, taskforge::Json::object(), "",
                                "", "2020-01-01T00:00:00Z", error));

    CHECK(!store.recordLesson(scope, "seguranca", "manual",
        "Sempre validar a entrada", "seed").empty());
    CHECK(!store.recordLesson(scope, "seguranca", "manual",
        "Nunca validar a entrada", "seed").empty());

    for (int i = 0; i < 3; ++i) {
        CHECK(!store.recordLesson(scope, "svg", "manual",
            "Regra distinta de svg numero " + std::to_string(i), "seed").empty());
    }

    ConsolidationOptions options;
    options.dormantAfterDays = 30;
    options.generalizeMinSources = 3;
    auto report = MemoryConsolidator::run(store, scope, options, error);
    CHECK(error.empty());
    CHECK(report.ok());
    CHECK(report.duplicates >= 2);
    CHECK(report.contradictions >= 2);
    CHECK(report.expired >= 1);
    CHECK(report.dormant >= 1);
    CHECK(report.generalizations >= 3);

    CHECK(store.getLessons(scope, "design").size() == 1);
    CHECK(store.getLessons(scope, "seguranca").size() == 1);
    const auto edges = store.listEdges(scope, "", 20000);
    size_t supersedes = 0;
    size_t contradicts = 0;
    size_t generalizes = 0;
    size_t candidates = 0;
    for (const auto& edge : edges) {
        if (edge.relation == "SUPERSEDES") ++supersedes;
        if (edge.relation == "CONTRADICTS") ++contradicts;
        if (edge.relation == "GENERALIZES") ++generalizes;
        if (edge.status == "candidate" && edge.relation == "USES_FONT") ++candidates;
    }
    CHECK(supersedes >= 1);
    CHECK(contradicts >= 4);
    CHECK(generalizes >= 3);
    CHECK(candidates == 1);

    taskforge::memory::MemoryEdgeRecord expiredRecord;
    CHECK(store.getEdge(scope, expiredEdge, expiredRecord));
    CHECK(expiredRecord.status == "superseded");
    CHECK(expiredRecord.metadata.find("expired") != std::string::npos);

    taskforge::memory::MemoryEdgeRecord rareDormant;
    CHECK(store.getEdge(scope, rareEdge, rareDormant));
    CHECK(!rareDormant.dormantAt.empty());
    CHECK(store.searchContext(scope, "Recurso Raro", 10).empty());

    auto summary = store.consolidationSummary(scope);
    CHECK(summary["candidate"].get<long long>() >= 1);
    CHECK(summary["superseded"].get<long long>() >= 2);
    CHECK(summary["dormant"].get<long long>() >= 1);
    CHECK(summary["conflicts"].get<long long>() >= 4);
    CHECK(summary["aliases"].get<long long>() >= 1);

    // Segunda passagem e idempotente.
    auto report2 = MemoryConsolidator::run(store, scope, options, error);
    CHECK(error.empty());
    CHECK(report2.ok());
    CHECK(report2.duplicates == 0);
    CHECK(report2.contradictions == 0);
    CHECK(report2.expired == 0);
    CHECK(report2.dormant == 0);
    CHECK(report2.generalizations == 0);

    store.close();

    sqlite3* raw = nullptr;
    CHECK(sqlite3_open_v2(dbPath.string().c_str(), &raw, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK);
    sqlite3_stmt* st = nullptr;
    CHECK(sqlite3_prepare_v2(raw, "SELECT COUNT(*) FROM memory_audit WHERE action IN "
                                  "('dedup_supersede','detect_contradiction','decay_dormant','generalize_domain');",
                             -1, &st, nullptr) == SQLITE_OK);
    CHECK(sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int(st, 0) >= 4);
    sqlite3_finalize(st);
    sqlite3_close(raw);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_hits_reinforce_and_clear_dormant) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-hits-reinforce");
    MemoryStore store((dir / "memory.db").string());
    std::string error;
    CHECK(store.open(error));
    const std::string scope = "project:hits-reinforce";
    CHECK(store.ensureScope(scope, "project", "", "hits"));
    const std::string root = store.ensureNode(scope, "node-r-root", "project", "Projeto");
    const std::string leaf = store.ensureNode(scope, "node-r-leaf", "entity", "Folha");
    const std::string edgeId = store.recordEdge(scope, root, leaf, "USES", taskforge::Json(),
                                                "", "", 0.7, "active", "test");
    CHECK(!edgeId.empty());
    taskforge::memory::MemoryEdgeRecord record;
    CHECK(store.getEdge(scope, edgeId, record));
    CHECK(store.updateEdgeState(scope, edgeId, "active", "", record.confidence,
                                taskforge::Json::object(), "", "2020-01-01T00:00:00Z",
                                "", error));

    CHECK(store.recordHit(scope, "run-r1", "agent-r", edgeId, "fact", true, false));
    CHECK(store.markHitsUsed(scope, "run-r1", "agent-r", {edgeId}) == 1);
    CHECK(store.finishHits(scope, "run-r1", "agent-r", "success"));
    CHECK(store.getEdge(scope, edgeId, record));
    CHECK(record.successCount == 1);
    CHECK(!record.lastUsed.empty());
    CHECK(record.dormantAt.empty());
    CHECK(std::abs(record.confidence - 0.7) < 1e-9);
    CHECK(record.utility > 0.5);

    CHECK(store.recordHit(scope, "run-r2", "agent-r", edgeId, "fact", true, false));
    CHECK(store.markHitsUsed(scope, "run-r2", "agent-r", {edgeId}) == 1);
    CHECK(store.finishHits(scope, "run-r2", "agent-r", "failure"));
    CHECK(store.getEdge(scope, edgeId, record));
    CHECK(record.failureCount == 1);
    // B3: utilidade muda com o uso; confianca continua sendo sustentacao.
    CHECK(std::abs(record.confidence - 0.7) < 1e-9);
    CHECK(record.utility < 0.5);

    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_playbook_gate_requires_distinct_validated_inputs) {
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_playbook_gate_" + stamp);
    const fs::path knowledgePath = root / ".arestrix" / "memory" / "memory.db";
    const fs::path telemetryPath = root / ".arestrix" / "telemetry" / "telemetry.db";
    const std::string pId = "playbook-gate-" + stamp;
    const std::string scope = "project:" + pId;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, knowledgePath.string()));
    CHECK(memory.configureTelemetry(pId, telemetryPath.string()));
    auto* store = memory.store(pId);
    CHECK(store != nullptr);

    auto episodeFor = [&](const std::string& hash) {
        MemoryEpisodeRecord episode;
        episode.runId = "run-" + hash;
        episode.nodeId = "agent";
        episode.kind = "agent_success";
        episode.content = "ok";
        episode.taskType = "gate_task";
        episode.outcome = "success";
        episode.inputHash = hash;
        episode.toolCalls = taskforge::Json::array({taskforge::Json{{"name", "read"}},
                                                    taskforge::Json{{"name", "write"}}});
        return memory.recordEpisode(pId, episode);
    };
    const std::string ep1 = episodeFor("hash-a");
    const std::string ep2 = episodeFor("hash-b");
    const std::string ep3 = episodeFor("hash-c");
    CHECK(!ep1.empty() && !ep2.empty() && !ep3.empty());

    const std::string candidate = store->recordPlaybook(
        scope, "gate_task", "Gate playbook",
        taskforge::Json::array({taskforge::Json{{"tool", "read"}},
                                taskforge::Json{{"tool", "write"}}}),
        taskforge::Json::object(), 0.6, "candidate", ep3, taskforge::Json::array(), 1, 0);
    CHECK(!candidate.empty());

    auto validate = [&](const std::string& episodeId) {
        MemoryValidationRecord validation;
        validation.episodeId = episodeId;
        validation.validatorId = "validator-test";
        validation.validatorVersion = "1";
        validation.ok = true;
        validation.score = 1.0;
        CHECK(!memory.recordValidation(pId, validation).empty());
    };
    validate(ep1);
    validate(ep2);
    CHECK(memory.listPlaybooks(pId, "gate_task", "active", 10).size() == 0);
    validate(ep3);
    CHECK(memory.listPlaybooks(pId, "gate_task", "active", 10).size() == 1);

    std::string error;
    CHECK(memory.unpromotePlaybook(pId, candidate, "teste", error));
    CHECK(error.empty());
    CHECK(memory.listPlaybooks(pId, "gate_task", "active", 10).size() == 0);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_playbook_gate_rejects_repeated_input) {
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_playbook_same_" + stamp);
    const std::string pId = "playbook-same-" + stamp;
    const std::string scope = "project:" + pId;
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(pId, (root / "telemetry.db").string()));
    auto* store = memory.store(pId);
    CHECK(store != nullptr);

    std::vector<std::string> episodes;
    for (int i = 0; i < 3; ++i) {
        MemoryEpisodeRecord episode;
        episode.runId = "same-" + std::to_string(i);
        episode.nodeId = "agent";
        episode.kind = "agent_success";
        episode.content = "ok";
        episode.taskType = "same_task";
        episode.outcome = "success";
        episode.inputHash = "same-input";
        episode.toolCalls = taskforge::Json::array({taskforge::Json{{"name", "read"}}});
        episodes.push_back(memory.recordEpisode(pId, episode));
    }
    const std::string candidate = store->recordPlaybook(
        scope, "same_task", "Same playbook",
        taskforge::Json::array({taskforge::Json{{"tool", "read"}}}),
        taskforge::Json::object(), 0.6, "candidate", episodes.back(),
        taskforge::Json::array(), 1, 0);
    CHECK(!candidate.empty());

    for (const auto& episodeId : episodes) {
        MemoryValidationRecord validation;
        validation.episodeId = episodeId;
        validation.validatorId = "validator-test";
        validation.validatorVersion = "1";
        validation.ok = true;
        CHECK(!memory.recordValidation(pId, validation).empty());
    }
    CHECK(memory.listPlaybooks(pId, "same_task", "active", 10).size() == 0);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_state_declared_cas_scopes_and_history) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_memory_state_" + stamp);
    const std::string pId = "state-test-" + stamp;
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(pId, (root / "telemetry.db").string()));

    const taskforge::Json schema = taskforge::Json::parse(R"({
        "type":"object",
        "properties":{"n":{"type":"integer","minimum":1},"label":{"type":"string","maxLength":20}},
        "required":["n"],
        "additionalProperties":false
    })");

    std::string error;
    CHECK(memory.declareStateKey(pId, "cursor", "project", schema, 4096, 0, "replace", 5, error));
    CHECK(error.empty());
    CHECK(memory.declareStateKey(pId, "item_cursor", "item", schema, 4096, 0, "replace", 5, error));
    CHECK(memory.declareStateKey(pId, "versioned", "task_type", schema, 4096, 0, "versioned", 2, error));
    CHECK(error.empty());

    // Chave nao declarada e recusada.
    CHECK(!memory.getState(pId, "missing", "item-a", "task-a", error).value("ok", true));
    error.clear();

    // Schema invalido nao altera o valor.
    CHECK(!memory.setState(pId, "cursor", "item-a", "task-a",
                           taskforge::Json::parse(R"({"n":0})"), false, 0, error).value("ok", true));
    error.clear();

    // Create-only, depois CAS.
    auto created = memory.setState(pId, "cursor", "item-a", "task-a",
                                   taskforge::Json::parse(R"({"n":1})"), false, 0, error);
    CHECK(created.value("ok", false));
    CHECK(created.value("version", 0LL) == 1);
    auto conflict = memory.setState(pId, "cursor", "item-a", "task-a",
                                    taskforge::Json::parse(R"({"n":2})"), false, 0, error);
    CHECK(!conflict.value("ok", true));
    CHECK(conflict.value("currentVersion", 0LL) == 1);
    auto updated = memory.setState(pId, "cursor", "item-a", "task-a",
                                   taskforge::Json::parse(R"({"n":2})"), true, 1, error);
    CHECK(updated.value("ok", false));
    CHECK(updated.value("version", 0LL) == 2);

    // Mudanca de schema marca o valor antigo como stale.
    CHECK(memory.declareStateKey(pId, "stale_key", "project", schema, 4096, 0, "replace", 5, error));
    CHECK(memory.setState(pId, "stale_key", "item-a", "task-a",
                          taskforge::Json::parse(R"({"n":1})"), false, 0, error).value("ok", false));
    taskforge::Json changedSchema = schema;
    changedSchema["properties"]["extra"] = taskforge::Json::parse(R"({"type":"string"})");
    CHECK(memory.declareStateKey(pId, "stale_key", "project", changedSchema, 4096, 0, "replace", 5, error));
    CHECK(memory.getState(pId, "stale_key", "item-a", "task-a", error).value("stale", false));

    // Escopo item nao vaza entre itens.
    CHECK(memory.setState(pId, "item_cursor", "item-a", "task-a",
                          taskforge::Json::parse(R"({"n":7})"), false, 0, error).value("ok", false));
    CHECK(!memory.getState(pId, "item_cursor", "item-b", "task-a", error).value("found", true));
    CHECK(memory.getState(pId, "item_cursor", "item-a", "task-a", error).value("found", false));

    // Lista nao devolve valores.
    const auto list = memory.listState(pId, "item-a", "task-a");
    CHECK(list.value("ok", false));
    for (const auto& item : list["keys"]) {
        CHECK(!item.contains("value"));
    }

    // Versionamento com poda K=2.
    CHECK(memory.setState(pId, "versioned", "item-a", "task-a",
                          taskforge::Json::parse(R"({"n":1})"), false, 0, error).value("ok", false));
    CHECK(memory.setState(pId, "versioned", "item-a", "task-a",
                          taskforge::Json::parse(R"({"n":2})"), true, 1, error).value("ok", false));
    CHECK(memory.setState(pId, "versioned", "item-a", "task-a",
                          taskforge::Json::parse(R"({"n":3})"), true, 2, error).value("ok", false));
    const auto history = memory.stateHistory(pId, "versioned", "item-a", "task-a", 10);
    CHECK(history.value("ok", false));
    CHECK(history["versions"].size() == 2);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_state_ttl_expires_on_read) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_memory_ttl_" + stamp);
    const std::string pId = "state-ttl-" + stamp;
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, (root / "memory.db").string()));
    std::string error;
    // TTL de 5s para nao flakar em runners lentos: a leitura imediata precisa
    // acontecer antes da expiracao mesmo com o runner sob carga.
    CHECK(memory.declareStateKey(pId, "short", "project", taskforge::Json::object(),
                                 1024, 5, "replace", 3, error));
    CHECK(memory.setState(pId, "short", "", "",
                          taskforge::Json::parse(R"({"v":1})"), false, 0, error).value("ok", false));
    CHECK(memory.getState(pId, "short", "", "", error).value("found", false));
    std::this_thread::sleep_for(std::chrono::milliseconds(5200));
    const auto expired = memory.getState(pId, "short", "", "", error);
    CHECK(!expired.value("found", true));
    CHECK(expired.value("expired", false));
    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_ab_protocol_validates_orders_and_analyzes_pairs) {
    using taskforge::memory::MemoryAbProtocol;

    auto suite = [] {
        taskforge::Json tasks = taskforge::Json::array();
        for (int i = 1; i <= 20; ++i) {
            char hash[65];
            std::snprintf(hash, sizeof(hash), "%064x", i);
            const char* category = i <= 12 ? "relevant" : (i <= 16 ? "control" : "known_failure");
            tasks.push_back(taskforge::Json{{"id", "task-" + std::to_string(i)},
                                            {"inputHash", std::string(hash)},
                                            {"category", category}});
        }
        return taskforge::Json{{"version", "memory-ab-v1"}, {"tasks", tasks}};
    }();
    std::string error;
    const auto valid = MemoryAbProtocol::validateSuite(suite, error);
    CHECK(valid.value("ok", false));
    CHECK(valid.value("relevant", 0LL) == 12);
    CHECK(valid.value("control", 0LL) == 4);
    CHECK(valid.value("knownFailure", 0LL) == 4);

    auto broken = suite;
    taskforge::Json shortTasks = taskforge::Json::array();
    for (int i = 0; i < 19; ++i) shortTasks.push_back(suite["tasks"][i]);
    broken["tasks"] = shortTasks;
    CHECK(!MemoryAbProtocol::validateSuite(broken, error).value("ok", true));

    const auto order1 = MemoryAbProtocol::buildRunOrder(suite, 2, 42, error);
    const auto order2 = MemoryAbProtocol::buildRunOrder(suite, 2, 42, error);
    CHECK(order1.value("ok", false));
    CHECK(order1["order"].size() == 80);
    CHECK(order1["order"].dump() == order2["order"].dump());

    taskforge::Json observations = taskforge::Json::array();
    for (int i = 1; i <= 20; ++i) {
        const std::string taskId = "task-" + std::to_string(i);
        const bool relevant = i <= 12;
        for (int repetition = 1; repetition <= 2; ++repetition) {
            observations.push_back(taskforge::Json{{"taskId", taskId}, {"arm", "on"},
                                                   {"repetition", repetition},
                                                   {"ok", relevant}, {"tokens", 100.0},
                                                   {"turns", 3.0}, {"cost", 0.02},
                                                   {"latencyMs", 120.0}});
            observations.push_back(taskforge::Json{{"taskId", taskId}, {"arm", "off"},
                                                   {"repetition", repetition},
                                                   {"ok", false}, {"tokens", 80.0},
                                                   {"turns", 3.0}, {"cost", 0.01},
                                                   {"latencyMs", 100.0}});
        }
    }
    observations.push_back(taskforge::Json{{"taskId", "task-1"}, {"arm", "on"},
                                           {"repetition", 3}, {"ok", false},
                                           {"errorClass", "provider_429"}});
    const auto report = MemoryAbProtocol::analyze(
        suite, taskforge::Json{{"observations", observations}}, 2, error);
    CHECK(report.value("ok", false));
    CHECK(report["primary"]["n"].get<long long>() == 20);
    CHECK(std::abs(report["primary"]["delta"].get<double>() - 0.6) < 1e-9);
    CHECK(report["primary"]["ciLow"].get<double>() <= report["primary"]["delta"].get<double>());
    CHECK(report["primary"]["ciHigh"].get<double>() >= report["primary"]["delta"].get<double>());
    CHECK(std::abs(report["secondary"]["tokens"]["delta"].get<double>() - 20.0) < 1e-9);
    CHECK(report.value("infraEvents", 0LL) == 1);
}

TEST(memory_ab_protocol_marks_invalid_tasks_and_counts_infra_retries) {
    using taskforge::memory::MemoryAbProtocol;

    taskforge::Json tasks = taskforge::Json::array();
    for (int i = 1; i <= 20; ++i) {
        char hash[65];
        std::snprintf(hash, sizeof(hash), "%064x", i);
        const char* category = i <= 12 ? "relevant" : (i <= 16 ? "control" : "known_failure");
        tasks.push_back(taskforge::Json{{"id", "task-" + std::to_string(i)},
                                        {"inputHash", std::string(hash)},
                                        {"category", category}});
    }
    taskforge::Json suite{{"version", "memory-ab-v1"}, {"tasks", tasks}};

    taskforge::Json observations = taskforge::Json::array();
    for (int i = 1; i <= 20; ++i) {
        const std::string taskId = "task-" + std::to_string(i);
        for (const char* arm : {"on", "off"}) {
            taskforge::Json observation{{"taskId", taskId}, {"arm", arm},
                                        {"repetition", 1}, {"ok", i != 1},
                                        {"tokens", 10.0}, {"turns", 2.0},
                                        {"cost", 0.0}, {"latencyMs", 10.0}};
            if (i == 1) observation["invalid"] = true;
            observations.push_back(observation);
        }
    }
    observations.push_back(taskforge::Json{{"taskId", "task-2"}, {"arm", "on"},
                                           {"repetition", 1}, {"errorClass", "provider_429"},
                                           {"infraRetries", 1}});

    std::string error;
    const auto report = MemoryAbProtocol::analyze(
        suite, taskforge::Json{{"observations", observations}}, 1, error);
    CHECK(report.value("ok", false));
    CHECK(report["primary"]["n"].get<long long>() == 19);
    CHECK(report["invalidTasks"].size() == 1);
    CHECK(report["invalidTasks"][0].get<std::string>() == "task-1");
    CHECK(report.value("infraEvents", 0LL) == 1);
    CHECK(report.value("infraRetries", 0LL) == 1);
    bool excludedInvalid = false;
    for (const auto& item : report["excluded"]) {
        if (item.value("taskId", std::string()) == "task-1" &&
            item.value("reason", std::string()) == "sem validador") {
            excludedInvalid = true;
        }
    }
    CHECK(excludedInvalid);
}

TEST(memory_trace_append_close_is_idempotent_and_counts_limits) {
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryTraceRecord;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-trace-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const fs::path db = root / "memory.db";
    const std::string scope = "project:trace-test";
    std::string error;

    MemoryStore store(db.string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "trace-test"));

    const long long versionBefore = store.knowledgeVersion();
    CHECK(!store.recordLesson(scope, "ab", "trigger", "regra", "seed").empty());
    const long long versionAfter = store.knowledgeVersion();
    CHECK(versionAfter > versionBefore);
    CHECK(store.getLessons(scope, "ab").size() == 1);
    CHECK(store.knowledgeVersion() == versionAfter);
    taskforge::memory::MemoryUsageRecord usage;
    usage.scopeId = scope;
    usage.runId = "read-only";
    usage.nodeId = "node";
    usage.totalTokens = 1;
    CHECK(store.recordUsage(usage));
    CHECK(store.knowledgeVersion() == versionAfter);

    MemoryTraceRecord trace;
    trace.scopeId = scope;
    trace.runId = "run-trace";
    trace.nodeId = "node";
    trace.itemId = "item";
    trace.taskType = "ab";
    trace.intentTemplateHash = "intent";
    trace.knowledgeVersion = versionAfter;

    taskforge::Json candidates = taskforge::Json::array();
    candidates.push_back(taskforge::Json{{"id", "lesson-1"}, {"kind", "lesson"}});
    candidates.push_back(taskforge::Json{{"id", "lesson-2"}, {"kind", "lesson"}});
    candidates.push_back(taskforge::Json{{"id", "lesson-3"}, {"kind", "lesson"}});
    taskforge::Json step{{"kind", "brief"}, {"query", "q"}, {"candidates", candidates}};
    CHECK(store.appendTrace(trace, step, 2, 2));
    CHECK(store.appendTrace(trace, step, 2, 2));
    CHECK(store.appendTrace(trace, step, 2, 2));

    CHECK(store.recordHit(scope, "run-trace", "node", "lesson-1", "lesson", true, true));
    MemoryEpisodeRecord episode;
    episode.scopeId = scope;
    episode.runId = "run-trace";
    episode.nodeId = "node";
    episode.itemId = "item";
    episode.kind = "agent_success";
    episode.content = "ok";
    episode.taskType = "ab";
    episode.outcome = "success";
    episode.inputHash = "input";
    episode.intentTemplateHash = "intent";
    CHECK(!store.recordEpisode(episode).empty());
    const bool closed = store.closeTrace(scope, "run-trace", "node", "success", "model-x", "default", true);
    if (!closed) std::cerr << "closeTrace error: " << store.lastError() << "\n";
    CHECK(closed);
    const auto first = store.getTrace(scope, "run-trace", "node");
    CHECK(first.value("traceId", std::string()).size() > 0);
    CHECK(first.value("model", std::string()) == "model-x");
    CHECK(first["steps"].size() == 2);
    CHECK(first.value("truncatedSteps", 0LL) == 1);
    CHECK(first["steps"][0]["truncatedCandidates"].get<long long>() == 1);
    CHECK(first["delivered"].size() == 1);
    CHECK(first["delivered"][0].get<std::string>() == "lesson-1");
    CHECK(first["used"].size() == 1);
    CHECK(first.value("knowledgeVersion", 0LL) == versionAfter);

    const std::string traceId = first.value("traceId", std::string());
    CHECK(store.appendTrace(trace, step, 2, 2));
    CHECK(store.getTrace(scope, "run-trace", "node").value("traceId", std::string()) == traceId);
    CHECK(store.getTrace(scope, "run-trace", "node")["steps"].size() == 2);

    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_knowledge_version_ignores_usage_columns) {
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-kv-usage-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const fs::path db = root / "memory.db";
    const std::string scope = "project:kv-usage-test";
    std::string error;
    MemoryStore store(db.string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "kv-usage-test"));
    const std::string subject = store.resolveNode(scope, "Guia", "entity");
    const std::string object = store.resolveNode(scope, "4.5:1", "value");
    const std::string edge = store.recordEdge(
        scope, subject, object, "MENTIONS", taskforge::Json::object(),
        "2026-01-01", "", 0.8, "active", "claim", "kv-test");
    CHECK(!edge.empty());

    auto execRaw = [&](const std::string& sql) {
        sqlite3* raw = nullptr;
        CHECK(sqlite3_open(db.string().c_str(), &raw) == SQLITE_OK);
        CHECK(sqlite3_exec(raw, sql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close(raw);
    };

    const long long edgeVersion = store.knowledgeVersion();
    execRaw("UPDATE memory_edge SET success_count=success_count+2,"
            "failure_count=failure_count+1,utility=0.75,last_used='2026-02-01' "
            "WHERE id='" + edge + "';");
    CHECK(store.knowledgeVersion() == edgeVersion);
    execRaw("UPDATE memory_edge SET status='rejected' WHERE id='" + edge + "';");
    const long long statusVersion = store.knowledgeVersion();
    CHECK(statusVersion > edgeVersion);
    execRaw("UPDATE memory_edge SET dormant_at='2026-03-01' WHERE id='" + edge + "';");
    CHECK(store.knowledgeVersion() > statusVersion);

    execRaw("INSERT INTO memory_playbook(id,scope_id,task_type,title,steps_json,"
            "preconditions_json,success_count,failure_count,confidence,status,source_ref,"
            "evidence_json,created_at,updated_at) VALUES('pb-kv','" + scope +
            "','t','T','[]','{}',0,0,0.5,'active','src','[]','2026-01-01','2026-01-01');");
    const long long playbookVersion = store.knowledgeVersion();
    execRaw("UPDATE memory_playbook SET success_count=3,failure_count=1,confidence=0.8 "
            "WHERE id='pb-kv';");
    CHECK(store.knowledgeVersion() == playbookVersion);
    execRaw("UPDATE memory_playbook SET status='candidate' WHERE id='pb-kv';");
    CHECK(store.knowledgeVersion() > playbookVersion);

    execRaw("INSERT INTO memory_path_schema(id,scope_id,signature,created_at) "
            "VALUES('psch-kv','" + scope + "','sig','2026-01-01');");
    execRaw("INSERT INTO memory_path(id,scope_id,revision,schema_id,task_type,state,"
            "intent_sample,access_json,created_at,updated_at) "
            "VALUES('path-kv','" + scope + "',1,'psch-kv','t','active','','{}',"
            "'2026-01-01','2026-01-01');");
    execRaw("INSERT INTO memory_path_stats(path_id,success,failure,last_tau,uses,"
            "distinct_inputs) VALUES('path-kv',1,0,0,1,1);");
    const long long pathVersion = store.knowledgeVersion();
    execRaw("UPDATE memory_path_stats SET success=9,uses=9,distinct_inputs=9 "
            "WHERE path_id='path-kv';");
    CHECK(store.knowledgeVersion() == pathVersion);

    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_credit_outbox_drains_once) {
    using taskforge::memory::MemoryCreditEvent;
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-outbox-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "credit-outbox-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    MemoryCreditEvent event;
    event.traceId = "trace-outbox";
    event.itemKey = "claim:outbox";
    event.taskType = "t";
    event.kind = "citation";
    event.origin = "origin-outbox";
    event.deltaSuccess = 0.5;
    CHECK(memory.appendCreditOutbox(projectId, {event}));
    const auto drained = memory.drainCreditOutbox(projectId);
    CHECK(drained.value("ok", false));
    CHECK(drained.value("drained", 0LL) == 1);
    const auto summary = memory.creditSummary(projectId);
    CHECK(summary.value("ok", false));
    CHECK(summary["summary"].value("events", 0LL) == 1);
    CHECK(memory.drainCreditOutbox(projectId).value("drained", -1LL) == 0);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_lexical_search_uses_ledger_ranking) {
    using taskforge::memory::MemoryCreditEvent;
    using taskforge::memory::MemoryHitRef;
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-ledger-lexical-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "ledger-lexical-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    const std::string lessonId =
        memory.recordLesson(projectId, "code", "t", "regra ledger lexical");
    CHECK(!lessonId.empty());
    CHECK(memory.configureUtility(projectId,
        taskforge::Json::parse(R"({"utility":{"source":"ledger"}})")));
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    MemoryCreditEvent event;
    event.traceId = "trace-ledger-lexical";
    event.itemKey = "lesson:" + lessonId;
    event.taskType = "code";
    event.kind = "citation";
    event.deltaSuccess = 1.0;
    CHECK(telemetry->recordCreditEvents("project:" + projectId, {event}));
    std::vector<MemoryHitRef> hits;
    const std::string result = memory.searchContext(
        projectId, "ledger", 5, {"code"}, &hits, "run", "node");
    CHECK(result.find("BUSCA LEXICAL") != std::string::npos);
    CHECK(result.find(lessonId) != std::string::npos);
    CHECK(!hits.empty());
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_audit_reassigns_failure_by_ablation) {
    using taskforge::memory::MemoryCreditEvent;
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-audit-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "credit-audit-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    CHECK(memory.configureCreditAudit(projectId,
        taskforge::Json::parse(R"({"creditAudit":{"enabled":true}})")));
    auto* telemetry = memory.telemetryStore(projectId);
    auto* knowledge = memory.store(projectId);
    CHECK(telemetry != nullptr);
    CHECK(knowledge != nullptr);
    const long long versionBefore = knowledge->knowledgeVersion();
    const std::string scope = "project:" + projectId;
    auto credit = [&](const std::string& trace, const std::string& item, const std::string& kind,
                      double success, double failure) {
        MemoryCreditEvent event;
        event.traceId = trace;
        event.itemKey = item;
        event.taskType = "class";
        event.kind = kind;
        event.origin = "origin";
        event.deltaSuccess = success;
        event.deltaFailure = failure;
        CHECK(telemetry->recordCreditEvents(scope, {event}));
    };
    credit("t1", "claim:c71", "citation", 1.0, 0.0);
    credit("t4b", "claim:c71", "citation", 0.0, 1.0);
    const auto request = taskforge::Json::parse(R"({
        "traceId":"t4b",
        "taskType":"class",
        "weight":1.0,
        "delivered":["claim:c52","claim:c71","claim:c86"],
        "cited":["claim:c71"],
        "arms":[
            {"kind":"baseline","ok":false},
            {"kind":"no_memory","ok":true},
            {"kind":"ablate","items":["claim:c52"],"ok":false},
            {"kind":"ablate","items":["claim:c71"],"ok":false},
            {"kind":"ablate","items":["claim:c86"],"ok":true}
        ]
    })");
    const auto result = memory.runCreditAudit(projectId, request);
    CHECK(result.value("ok", false));
    CHECK(result.value("status", std::string()) == "applied");
    CHECK(result["decisive"].size() == 1);
    CHECK(result["decisive"][0].get<std::string>() == "claim:c86");
    const double c71 = telemetry->utilityFor(scope, "claim:c71", "class").value("utility", 0.0);
    const double c86 = telemetry->utilityFor(scope, "claim:c86", "class").value("utility", 0.0);
    CHECK(std::abs(c71 - 2.0 / 3.0) < 1e-9);
    CHECK(std::abs(c86 - 1.0 / 3.0) < 1e-9);
    CHECK(knowledge->knowledgeVersion() == versionBefore);
    const long long eventsAfterFirst = telemetry->creditSummary(scope).value("events", 0LL);
    const auto again = memory.runCreditAudit(projectId, request);
    CHECK(again.value("ok", false));
    CHECK(telemetry->creditSummary(scope).value("events", 0LL) == eventsAfterFirst);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_audit_skips_when_no_memory_fails_or_infra) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-audit-skip-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "credit-audit-skip-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    const auto base = taskforge::Json::parse(R"({
        "traceId":"t4b","taskType":"class","weight":1.0,
        "delivered":["claim:c52","claim:c71","claim:c86"],"cited":["claim:c71"]
    })");
    auto noMemory = base;
    noMemory["arms"] = taskforge::Json::parse(R"([
        {"kind":"baseline","ok":false},
        {"kind":"no_memory","ok":false},
        {"kind":"ablate","items":["claim:c86"],"ok":true}
    ])");
    const auto noAdjust = memory.runCreditAudit(projectId, noMemory);
    CHECK(noAdjust.value("status", std::string()) == "no_adjustment");

    auto infra = base;
    infra["arms"] = taskforge::Json::parse(R"([
        {"kind":"baseline","ok":false},
        {"kind":"ablate","items":["claim:c86"],"ok":true,"infra":true}
    ])");
    const auto inconclusive = memory.runCreditAudit(projectId, infra);
    CHECK(inconclusive.value("status", std::string()) == "inconclusive");
    CHECK(inconclusive.value("reason", std::string()) == "infra_failure");

    auto unstable = base;
    unstable["repetitions"] = 2;
    unstable["arms"] = taskforge::Json::parse(R"([
        {"kind":"baseline","ok":false},
        {"kind":"no_memory","ok":true},
        {"kind":"ablate","items":["claim:c86"],"ok":true},
        {"kind":"ablate","items":["claim:c86"],"ok":false}
    ])");
    const auto unstableResult = memory.runCreditAudit(projectId, unstable);
    CHECK(unstableResult.value("status", std::string()) == "inconclusive");
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_validator_audit_computes_wilson_weight) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-validator-audit-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "validator-audit-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    for (int i = 0; i < 20; ++i) {
        const auto result = memory.recordValidatorAudit(projectId, taskforge::Json{
            {"validator", "v1"},
            {"traceId", "trace-" + std::to_string(i)},
            {"reviewer", "human"},
            {"verdict", i < 3 ? "rejected" : "accepted"}});
        CHECK(result.value("ok", false));
    }
    const auto summary = memory.validatorAuditSummary(projectId, "v1");
    CHECK(summary.value("ok", false));
    const auto stats = summary["validator"];
    CHECK(stats.value("audits", 0LL) == 20);
    CHECK(stats.value("rejections", 0LL) == 3);
    CHECK(std::abs(stats.value("divergence", 0.0) - 0.15) < 1e-9);
    CHECK(std::abs(stats.value("weight", 0.0) - 0.85) < 1e-9);
    CHECK(stats.value("wilsonLow", 0.0) > 0.04);
    CHECK(stats.value("wilsonHigh", 0.0) < 0.37);
    CHECK(std::abs(memory.validatorWeight(projectId, "v1") - 0.85) < 1e-9);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_audit_sampler_uses_executor) {
    using taskforge::memory::CreditAuditExecutionRequest;
    using taskforge::memory::CreditAuditExecutionResult;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryTaskSnapshotRecord;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-audit-sampler-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "credit-audit-sampler-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    CHECK(memory.configureCreditAudit(projectId, taskforge::Json::parse(
        R"({"creditAudit":{"enabled":true,"sampleRate":1.0,"maxAuditsPerDay":20,"maxTokensPerDay":100}})")));
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    MemoryTraceRecord trace;
    trace.traceId = "trace-sampler";
    trace.scopeId = scope;
    trace.runId = "run1";
    trace.nodeId = "node1";
    trace.taskType = "class";
    trace.inputHash = "input-hash";
    trace.outcome = "failure";
    CHECK(telemetry->appendTrace(trace, taskforge::Json{{"kind", "test"}}));
    taskforge::memory::MemoryEpisodeRecord episode;
    episode.scopeId = scope;
    episode.runId = "run1";
    episode.nodeId = "node1";
    episode.kind = "task";
    episode.content = "audit sampler task";
    episode.taskType = "class";
    episode.outcome = "failure";
    const std::string episodeId = telemetry->recordEpisode(episode);
    CHECK(!episodeId.empty());
    MemoryValidationRecord validation;
    validation.scopeId = scope;
    validation.runId = "run1";
    validation.nodeId = "node1";
    validation.episodeId = episodeId;
    validation.validatorId = "v1";
    validation.ok = false;
    CHECK(!telemetry->recordValidation(validation).empty());
    CHECK(telemetry->recordHit(scope, "run1", "node1", "edge:1", "fact",
                                true, false, "failure"));
    CHECK(telemetry->recordHit(scope, "run1", "node1", "edge:2", "fact",
                                true, false, "failure"));
    MemoryTaskSnapshotRecord snapshot;
    snapshot.traceId = "trace-sampler";
    snapshot.scopeId = scope;
    snapshot.inputHash = "input-hash";
    snapshot.inputJson = "{}";
    snapshot.expiresAt = "2999-01-01T00:00:00Z";
    CHECK(telemetry->saveTaskSnapshot(snapshot));

    int calls = 0;
    int budgetChecks = 0;
    int budgetReconciles = 0;
    memory.setCreditAuditBudget([&](const taskforge::Json& request) {
        if (request.value("reconcile", false)) {
            ++budgetReconciles;
            CHECK(request.value("actualTokens", 0LL) == 10);
        } else {
            ++budgetChecks;
        }
        return taskforge::Json{{"ok", true}, {"allowed", true}};
    });
    memory.setCreditAuditExecutor([&](const CreditAuditExecutionRequest& request) {
        ++calls;
        CHECK(request.traceId == "trace-sampler");
        CHECK(request.containerPlan.value("networkMode", std::string()) == "none");
        CHECK(request.containerPlan.value("allowFallbackToHost", true) == false);
        CreditAuditExecutionResult result;
        result.ok = true;
        result.tokens = 10;
        result.arms = taskforge::Json::parse(R"([
            {"kind":"baseline","ok":false},
            {"kind":"no_memory","ok":true},
            {"kind":"ablate","items":["edge:2"],"ok":true}
        ])");
        return result;
    });
    const auto first = memory.auditCredit(projectId);
    CHECK(first.value("ok", false));
    CHECK(first.value("selected", 0LL) == 1);
    CHECK(first.value("applied", 0LL) == 1);
    CHECK(calls == 1);
    CHECK(budgetChecks == 1);
    CHECK(budgetReconciles == 1);
    const auto audit = telemetry->getCreditAudit(scope, "trace-sampler");
    CHECK(audit.value("status", std::string()) == "applied");
    const auto second = memory.auditCredit(projectId);
    CHECK(second.value("ok", false));
    CHECK(second.value("selected", 0LL) == 0);
    CHECK(calls == 1);
    memory.setCreditAuditBudget({});
    memory.setCreditAuditExecutor({});
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_audit_sampler_marks_missing_snapshot) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-audit-reason-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "credit-audit-reason-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    CHECK(memory.configureCreditAudit(projectId, taskforge::Json::parse(
        R"({"creditAudit":{"enabled":true,"sampleRate":1.0}})")));
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    MemoryTraceRecord trace;
    trace.traceId = "trace-no-snapshot";
    trace.scopeId = scope;
    trace.runId = "run2";
    trace.nodeId = "node2";
    trace.taskType = "class";
    trace.outcome = "failure";
    CHECK(telemetry->appendTrace(trace, taskforge::Json{{"kind", "test"}}));
    taskforge::memory::MemoryEpisodeRecord episode;
    episode.scopeId = scope;
    episode.runId = "run2";
    episode.nodeId = "node2";
    episode.kind = "task";
    episode.content = "no snapshot";
    episode.taskType = "class";
    episode.outcome = "failure";
    const std::string episodeId = telemetry->recordEpisode(episode);
    CHECK(!episodeId.empty());
    MemoryValidationRecord validation;
    validation.scopeId = scope;
    validation.runId = "run2";
    validation.nodeId = "node2";
    validation.episodeId = episodeId;
    validation.validatorId = "v1";
    validation.ok = false;
    CHECK(!telemetry->recordValidation(validation).empty());
    CHECK(telemetry->recordHit(scope, "run2", "node2", "edge:1", "fact",
                                true, false, "failure"));
    const auto result = memory.auditCredit(projectId);
    CHECK(result.value("ok", false));
    CHECK(result.value("selected", 0LL) == 0);
    CHECK(result.value("notAuditable", 0LL) == 1);
    const auto audit = telemetry->getCreditAudit(scope, "trace-no-snapshot");
    CHECK(audit.value("status", std::string()) == "not_auditable");
    CHECK(audit.value("reason", std::string()) == "no_snapshot");
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_audit_container_plan_is_restricted) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-audit-container-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "credit-audit-container-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    CHECK(memory.configureCreditAudit(projectId, taskforge::Json::parse(R"({
        "creditAudit":{"enabled":true,"containerImage":"arestrix/audit:test",
        "containerMemoryMB":640,"containerTimeoutSeconds":120,"containerPidsLimit":128}
    })")));
    const auto plan = memory.creditAuditContainerPlan(
        projectId, taskforge::Json{{"workspaceRef", "/tmp/arm-a"}});
    CHECK(plan.value("image", std::string()) == "arestrix/audit:test");
    CHECK(plan.value("isolation", std::string()) == "container");
    CHECK(plan.value("networkMode", std::string()) == "none");
    CHECK(plan.value("rootFilesystem", std::string()) == "read_only");
    CHECK(plan.value("allowFallbackToHost", true) == false);
    CHECK(plan.value("memoryMB", 0LL) == 640);
    CHECK(plan.value("timeoutSeconds", 0LL) == 120);
    CHECK(plan.value("pidsLimit", 0LL) == 128);
    CHECK(plan.value("secretsMounted", true) == false);
    CHECK(plan.value("memoryDatabasesMounted", true) == false);
    CHECK(plan.value("oneContainerPerArm", false));
    CHECK(plan["workspace"].value("source", std::string()) == "/tmp/arm-a");
    CHECK(plan["allowedTools"].size() == 6);
    CHECK(plan["disabledTools"].size() == 7);
    CHECK(plan["mcpServers"].size() == 0);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_audit_marks_missing_container) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-audit-no-container-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "audit-no-container-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    CHECK(memory.configureCreditAudit(projectId, taskforge::Json::parse(
        R"({"creditAudit":{"enabled":true,"sampleRate":1.0}})")));
    memory.setCreditAuditContainerProbe([]() { return false; });
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    MemoryTraceRecord trace;
    trace.traceId = "trace-no-container";
    trace.scopeId = scope;
    trace.runId = "run3";
    trace.nodeId = "node3";
    trace.taskType = "class";
    trace.outcome = "failure";
    CHECK(telemetry->appendTrace(trace, taskforge::Json{{"kind", "test"}}));
    taskforge::memory::MemoryEpisodeRecord episode;
    episode.scopeId = scope;
    episode.runId = "run3";
    episode.nodeId = "node3";
    episode.kind = "task";
    episode.content = "no container";
    episode.taskType = "class";
    episode.outcome = "failure";
    const std::string episodeId = telemetry->recordEpisode(episode);
    CHECK(!episodeId.empty());
    MemoryValidationRecord validation;
    validation.scopeId = scope;
    validation.runId = "run3";
    validation.nodeId = "node3";
    validation.episodeId = episodeId;
    validation.validatorId = "v1";
    validation.ok = false;
    CHECK(!telemetry->recordValidation(validation).empty());
    CHECK(telemetry->recordHit(scope, "run3", "node3", "edge:1", "fact",
                                true, false, "failure"));
    const auto result = memory.auditCredit(projectId);
    CHECK(result.value("ok", false));
    CHECK(result.value("containerAvailable", true) == false);
    CHECK(result.value("notAuditable", 0LL) == 1);
    const auto audit = telemetry->getCreditAudit(scope, "trace-no-container");
    CHECK(audit.value("status", std::string()) == "not_auditable");
    CHECK(audit.value("reason", std::string()) == "no_container");
    memory.setCreditAuditContainerProbe({});
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_audit_sampler_stops_on_budget) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryTaskSnapshotRecord;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-audit-budget-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path base = root / "base";
    fs::create_directories(base, ec);
    const std::string projectId = "audit-budget-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    CHECK(memory.configureCreditAudit(projectId, taskforge::Json::parse(
        R"({"creditAudit":{"enabled":true,"sampleRate":1.0,"maxTokensPerDay":100}})")));
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    MemoryTraceRecord trace;
    trace.traceId = "trace-budget";
    trace.scopeId = scope;
    trace.runId = "run-budget";
    trace.nodeId = "node-budget";
    trace.taskType = "class";
    trace.outcome = "failure";
    CHECK(telemetry->appendTrace(trace, taskforge::Json{{"kind", "test"}}));
    taskforge::memory::MemoryEpisodeRecord episode;
    episode.scopeId = scope;
    episode.runId = "run-budget";
    episode.nodeId = "node-budget";
    episode.kind = "task";
    episode.content = "budget";
    episode.taskType = "class";
    episode.outcome = "failure";
    const std::string episodeId = telemetry->recordEpisode(episode);
    CHECK(!episodeId.empty());
    MemoryValidationRecord validation;
    validation.scopeId = scope;
    validation.runId = "run-budget";
    validation.nodeId = "node-budget";
    validation.episodeId = episodeId;
    validation.validatorId = "v1";
    validation.ok = false;
    CHECK(!telemetry->recordValidation(validation).empty());
    CHECK(telemetry->recordHit(scope, "run-budget", "node-budget", "missing-edge",
                                "fact", true, false, "failure"));
    MemoryTaskSnapshotRecord snapshot;
    snapshot.traceId = "trace-budget";
    snapshot.scopeId = scope;
    snapshot.workspaceKind = "path";
    snapshot.workspaceRef = base.string();
    snapshot.expiresAt = "2999-01-01T00:00:00Z";
    CHECK(telemetry->saveTaskSnapshot(snapshot));
    int executorCalls = 0;
    memory.setCreditAuditBudget([](const taskforge::Json&) {
        return taskforge::Json{{"ok", true}, {"allowed", false},
                               {"reason", "gateway_budget"}};
    });
    memory.setCreditAuditExecutor([&](const taskforge::memory::CreditAuditExecutionRequest&) {
        ++executorCalls;
        return taskforge::memory::CreditAuditExecutionResult{};
    });
    const auto result = memory.auditCredit(projectId);
    CHECK(result.value("ok", false));
    CHECK(result.value("budgetExhausted", 0LL) == 1);
    CHECK(result.value("selected", -1LL) == 0);
    CHECK(executorCalls == 0);
    const auto audit = telemetry->getCreditAudit(scope, "trace-budget");
    CHECK(audit.value("status", std::string()) == "budget_exhausted");
    CHECK(audit.value("reason", std::string()) == "gateway_budget");
    memory.setCreditAuditBudget({});
    memory.setCreditAuditExecutor({});
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_audit_marks_external_and_expired) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryTaskSnapshotRecord;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-audit-reasons-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path base = root / "base";
    fs::create_directories(base, ec);
    const std::string projectId = "audit-reasons-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    CHECK(memory.configureCreditAudit(projectId, taskforge::Json::parse(
        R"({"creditAudit":{"enabled":true,"sampleRate":1.0,"maxSnapshotBytes":1024}})")));
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;

    auto addCase = [&](const std::string& traceId, const std::string& runId,
                       const std::string& nodeId, const taskforge::Json& tools,
                       const std::string& expiresAt) {
        MemoryTraceRecord trace;
        trace.traceId = traceId;
        trace.scopeId = scope;
        trace.runId = runId;
        trace.nodeId = nodeId;
        trace.taskType = "class";
        trace.outcome = "failure";
        CHECK(telemetry->appendTrace(trace, taskforge::Json{{"kind", "test"}}));
        taskforge::memory::MemoryEpisodeRecord episode;
        episode.scopeId = scope;
        episode.runId = runId;
        episode.nodeId = nodeId;
        episode.kind = "task";
        episode.content = "audit reason";
        episode.taskType = "class";
        episode.outcome = "failure";
        episode.toolCalls = tools;
        const std::string episodeId = telemetry->recordEpisode(episode);
        CHECK(!episodeId.empty());
        MemoryValidationRecord validation;
        validation.scopeId = scope;
        validation.runId = runId;
        validation.nodeId = nodeId;
        validation.episodeId = episodeId;
        validation.validatorId = "v1";
        validation.ok = false;
        CHECK(!telemetry->recordValidation(validation).empty());
        CHECK(telemetry->recordHit(scope, runId, nodeId, "missing-edge", "fact",
                                    true, false, "failure"));
        MemoryTaskSnapshotRecord snapshot;
        snapshot.traceId = traceId;
        snapshot.scopeId = scope;
        snapshot.workspaceKind = "path";
        snapshot.workspaceRef = base.string();
        snapshot.expiresAt = expiresAt;
        CHECK(telemetry->saveTaskSnapshot(snapshot));
    };
    addCase("trace-external", "run-ext", "node-ext",
            taskforge::Json::parse(R"([{"tool":"mcp__demo"}])"),
            "2999-01-01T00:00:00Z");
    addCase("trace-expired", "run-exp", "node-exp",
            taskforge::Json::array(), "2000-01-01T00:00:00Z");
    const auto result = memory.auditCredit(projectId);
    CHECK(result.value("ok", false));
    CHECK(result.value("notAuditable", 0LL) == 2);
    const auto external = telemetry->getCreditAudit(scope, "trace-external");
    CHECK(external.value("status", std::string()) == "not_auditable");
    CHECK(external.value("reason", std::string()) == "external_effects");
    const auto expired = telemetry->getCreditAudit(scope, "trace-expired");
    CHECK(expired.value("status", std::string()) == "not_auditable");
    CHECK(expired.value("reason", std::string()) == "snapshot_expired");

    const auto tooLarge = memory.saveTaskSnapshot(projectId, taskforge::Json{
        {"traceId", "trace-big"},
        {"inputHash", "h"},
        {"input", taskforge::Json::object()},
        {"workspaceKind", "path"},
        {"workspaceRef", base.string()},
        {"bytes", 2048}});
    CHECK(tooLarge.value("ok", true) == false);
    CHECK(tooLarge.value("reason", std::string()) == "snapshot_too_large");
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_audit_prepares_isolated_workspaces) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryTaskSnapshotRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-audit-workspace-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path base = root / "base";
    fs::create_directories(base / "src", ec);
    fs::create_directories(base / ".arestrix", ec);
    fs::create_directories(base / "node_modules", ec);
    {
        std::ofstream out(base / "src" / "a.txt");
        out << "conteudo";
    }
    {
        std::ofstream out(base / ".arestrix" / "secret.txt");
        out << "nao copiar";
    }
    {
        std::ofstream out(base / "node_modules" / "x.txt");
        out << "nao copiar";
    }
    const std::string projectId = "audit-workspace-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    CHECK(memory.configureCreditAudit(projectId, taskforge::Json::parse(
        R"({"creditAudit":{"enabled":true}})")));
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    MemoryTaskSnapshotRecord snapshot;
    snapshot.traceId = "trace-ws";
    snapshot.scopeId = scope;
    snapshot.workspaceKind = "path";
    snapshot.workspaceRef = base.string();
    snapshot.expiresAt = "2999-01-01T00:00:00Z";
    CHECK(telemetry->saveTaskSnapshot(snapshot));
    const auto prepared = memory.prepareCreditAuditWorkspaces(
        projectId, "trace-ws", taskforge::Json::parse(R"(["baseline","ablate:c86"])"));
    CHECK(prepared.value("ok", false));
    CHECK(prepared["arms"].size() == 2);
    const fs::path armA(prepared["arms"][0].value("workspace", std::string()));
    const fs::path armB(prepared["arms"][1].value("workspace", std::string()));
    CHECK(armA != armB);
    CHECK(fs::exists(armA / "src" / "a.txt", ec));
    CHECK(fs::exists(armB / "src" / "a.txt", ec));
    CHECK(!fs::exists(armA / ".arestrix", ec));
    CHECK(!fs::exists(armA / "node_modules", ec));
    {
        std::ofstream out(armA / "src" / "only-a.txt");
        out << "a";
    }
    CHECK(fs::exists(armA / "src" / "only-a.txt", ec));
    CHECK(!fs::exists(armB / "src" / "only-a.txt", ec));
    CHECK(prepared["container"].value("networkMode", std::string()) == "none");
    const auto cleanup = memory.cleanupCreditAuditWorkspaces(projectId, "trace-ws");
    CHECK(cleanup.value("ok", false));
    CHECK(!fs::exists(prepared.value("root", std::string()), ec));
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_rekey_moves_edge_events_to_claim_key) {
    using taskforge::memory::MemoryCreditEvent;
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-rekey-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "credit-rekey-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    auto* store = memory.store(projectId);
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(store != nullptr);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    const std::string nodeA = store->ensureNode(scope, "node-a", "entity", "A");
    const std::string nodeB = store->ensureNode(scope, "node-b", "entity", "B");
    CHECK(!nodeA.empty());
    CHECK(!nodeB.empty());
    const std::string edge = store->recordEdge(
        scope, nodeA, nodeB, "USES", taskforge::Json(), "", "", 0.5, "active",
        "agent", "", taskforge::Json::object(), "", "claim:rekey");
    CHECK(!edge.empty());
    MemoryCreditEvent event;
    event.traceId = "trace-rekey";
    event.itemKey = "edge:" + edge;
    event.taskType = "class";
    event.kind = "citation";
    event.deltaFailure = 1.0;
    CHECK(telemetry->recordCreditEvents(scope, {event}));
    const auto result = memory.rekeyCreditItems(projectId);
    CHECK(result.value("ok", false));
    CHECK(result.value("moved", 0LL) == 1);
    const auto rekeyed = telemetry->utilityFor(scope, "claim:rekey", "class");
    CHECK(rekeyed.value("events", 0LL) == 1);
    CHECK(std::abs(rekeyed.value("f", 0.0) - 1.0) < 1e-9);
    CHECK(telemetry->utilityFor(scope, "edge:" + edge, "class").value("events", -1LL) == 0);
    const auto again = memory.rekeyCreditItems(projectId);
    CHECK(again.value("moved", -1LL) == 0);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_audit_container_executor_runs_arms) {
    using taskforge::memory::CreditAuditExecutionRequest;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryTaskSnapshotRecord;
    namespace fs = std::filesystem;
    namespace sb = taskforge::sandbox;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-audit-executor-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path base = root / "base";
    fs::create_directories(base, ec);
    {
        std::ofstream out(base / "input.txt");
        out << "entrada";
    }
    const std::string projectId = "audit-executor-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    MemoryTaskSnapshotRecord snapshot;
    snapshot.traceId = "trace-exec";
    snapshot.scopeId = scope;
    snapshot.workspaceKind = "path";
    snapshot.workspaceRef = base.string();
    snapshot.expiresAt = "2999-01-01T00:00:00Z";
    CHECK(telemetry->saveTaskSnapshot(snapshot));

    int calls = 0;
    bool sawArmEnv = false;
    CreditAuditExecutionRequest request;
    request.projectId = projectId;
    request.scopeId = scope;
    request.traceId = "trace-exec";
    request.taskType = "class";
    request.nodeId = "node1";
    request.validator = "v1";
    request.inputHash = "input-hash";
    request.containerCommand = "run-arm";
    request.delivered = {"claim:a", "claim:b", "claim:c"};
    request.cited = {"claim:a"};
    request.suspectItems = {"claim:b", "claim:c"};
    request.pairwiseTopM = 2;
    request.repetitions = 1;
    auto result = taskforge::rt::runCreditAuditInContainers(
        request,
        taskforge::rt::CreditAuditContainerExecutorOptions{},
        [&](const sb::ExecutionParams& params) {
            ++calls;
            sawArmEnv = params.envVars.count("ARESTRIX_AUDIT_ARM_JSON") != 0;
            CHECK(params.policy.isolation == sb::IsolationType::Container);
            CHECK(params.policy.network == sb::NetworkAccess::EgressLlmOnly);
            CHECK(!params.policy.allowFallbackToHost);
            CHECK(params.workingDir.find("audit-workspaces") != std::string::npos);
            const auto payload = taskforge::jsonutil::tryParse(
                params.envVars.at("ARESTRIX_AUDIT_ARM_JSON"));
            CHECK(payload && payload->is_object());
            const std::string kind = payload->value("kind", std::string());
            sb::ExecutionResult res;
            res.exitCode = 0;
            res.stdoutOutput = (kind == "no_memory" || kind == "pair")
                ? R"({"ok":true,"tokens":5})"
                : R"({"ok":false,"tokens":5})";
            return res;
        });
    CHECK(result.ok);
    CHECK(calls == 6);
    CHECK(sawArmEnv);
    CHECK(result.tokens == 30);
    CHECK(result.arms.size() == 6);
    CHECK(result.arms[0].value("kind", std::string()) == "baseline");
    CHECK(result.arms[1].value("kind", std::string()) == "no_memory");
    const auto audit = memory.runCreditAudit(projectId, taskforge::Json{
        {"traceId", "trace-exec"},
        {"taskType", "class"},
        {"validator", "v1"},
        {"delivered", request.delivered},
        {"cited", request.cited},
        {"arms", result.arms},
        {"tokens", result.tokens}});
    CHECK(audit.value("ok", false));
    CHECK(audit.value("status", std::string()) == "applied");
    CHECK(audit["decisive"].size() == 2);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_uses_single_claim_key_and_presence_low_res) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-credit-claim-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "credit-claim-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    auto* store = memory.store(projectId);
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(store != nullptr);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    const std::string subject = store->ensureNode(scope, "n-subject", "entity", "Subject");
    const std::string objectA = store->ensureNode(scope, "n-object-a", "entity", "A");
    const std::string objectB = store->ensureNode(scope, "n-object-b", "entity", "B");
    const std::string edgeA = store->recordEdge(
        scope, subject, objectA, "USES", taskforge::Json(), "", "", 0.8, "active",
        "claim", "", taskforge::Json::object(), "", "claim:same");
    const std::string edgeB = store->recordEdge(
        scope, subject, objectB, "USES", taskforge::Json(), "", "", 0.8, "active",
        "claim", "", taskforge::Json::object(), "", "claim:same");
    CHECK(!edgeA.empty());
    CHECK(!edgeB.empty());

    taskforge::memory::MemoryEpisodeRecord episode;
    episode.scopeId = scope;
    episode.runId = "run-claim";
    episode.nodeId = "node-claim";
    episode.kind = "task";
    episode.content = "claim credit";
    episode.taskType = "class";
    episode.outcome = "failure";
    const std::string episodeId = telemetry->recordEpisode(episode);
    CHECK(!episodeId.empty());
    CHECK(telemetry->recordHit(scope, "run-claim", "node-claim", edgeA, "fact",
                                true, true, "failure"));
    CHECK(telemetry->recordHit(scope, "run-claim", "node-claim", edgeB, "fact",
                                true, true, "failure"));
    MemoryValidationRecord validation;
    validation.scopeId = scope;
    validation.runId = "run-claim";
    validation.nodeId = "node-claim";
    validation.episodeId = episodeId;
    validation.validatorId = "v1";
    validation.ok = false;
    CHECK(!memory.recordValidation(projectId, validation, false).empty());
    const auto same = telemetry->utilityFor(scope, "claim:same", "class");
    CHECK(same.value("events", 0LL) == 1);
    CHECK(std::abs(same.value("f", 0.0) - 1.0) < 1e-9);
    CHECK(telemetry->utilityFor(scope, "edge:" + edgeA, "class").value("events", -1LL) == 0);
    CHECK(telemetry->utilityFor(scope, "edge:" + edgeB, "class").value("events", -1LL) == 0);

    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_presence_low_res_splits_delivered_items) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-credit-presence-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "credit-presence-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    std::vector<std::string> lessons;
    for (int i = 0; i < 4; ++i) {
        const std::string id = memory.recordLesson(
            projectId, "class", "t", "regra " + std::to_string(i));
        CHECK(!id.empty());
        lessons.push_back(id);
    }
    taskforge::memory::MemoryEpisodeRecord episode;
    episode.scopeId = scope;
    episode.runId = "run-presence";
    episode.nodeId = "node-presence";
    episode.kind = "task";
    episode.content = "presence";
    episode.taskType = "class";
    episode.outcome = "success";
    const std::string episodeId = telemetry->recordEpisode(episode);
    CHECK(!episodeId.empty());
    for (const auto& id : lessons) {
        CHECK(telemetry->recordHit(scope, "run-presence", "node-presence", id, "lesson",
                                    true, false, "success"));
    }
    MemoryValidationRecord validation;
    validation.scopeId = scope;
    validation.runId = "run-presence";
    validation.nodeId = "node-presence";
    validation.episodeId = episodeId;
    validation.validatorId = "v1";
    validation.ok = true;
    CHECK(!memory.recordValidation(projectId, validation, false).empty());
    for (const auto& id : lessons) {
        const auto utility = telemetry->utilityFor(scope, "lesson:" + id, "class");
        CHECK(utility.value("events", 0LL) == 1);
        CHECK(std::abs(utility.value("s", 0.0) - 0.25) < 1e-9);
        CHECK(std::abs(utility.value("lowRes", 0.0) - 0.25) < 1e-9);
    }
    CHECK(telemetry->creditSummary(scope).value("events", 0LL) == 4);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_applies_validator_weight) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-validator-weight-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "validator-weight-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    for (int i = 0; i < 20; ++i) {
        const auto audit = memory.recordValidatorAudit(projectId, taskforge::Json{
            {"validator", "v1"},
            {"traceId", "trace-" + std::to_string(i)},
            {"reviewer", "human"},
            {"verdict", i < 3 ? "rejected" : "accepted"}});
        CHECK(audit.value("ok", false));
    }
    CHECK(std::abs(memory.validatorWeight(projectId, "v1") - 0.85) < 1e-9);
    const std::string lesson = memory.recordLesson(
        projectId, "class", "t", "regra com peso");
    CHECK(!lesson.empty());
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    taskforge::memory::MemoryEpisodeRecord episode;
    episode.scopeId = scope;
    episode.runId = "run-weight";
    episode.nodeId = "node-weight";
    episode.kind = "task";
    episode.content = "weight";
    episode.taskType = "class";
    episode.outcome = "success";
    const std::string episodeId = telemetry->recordEpisode(episode);
    CHECK(!episodeId.empty());
    CHECK(telemetry->recordHit(scope, "run-weight", "node-weight", lesson, "lesson",
                                true, false, "success"));
    MemoryValidationRecord validation;
    validation.scopeId = scope;
    validation.runId = "run-weight";
    validation.nodeId = "node-weight";
    validation.episodeId = episodeId;
    validation.validatorId = "v1";
    validation.ok = true;
    CHECK(!memory.recordValidation(projectId, validation, false).empty());
    const auto utility = telemetry->utilityFor(scope, "lesson:" + lesson, "class");
    CHECK(utility.value("events", 0LL) == 1);
    CHECK(std::abs(utility.value("s", 0.0) - 0.85) < 1e-9);
    CHECK(std::abs(utility.value("lowRes", 0.0) - 0.85) < 1e-9);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_audit_full_t4b_scenario) {
    // F5-T1..F5-T5, F5-T7. Este teste reproduz o caso T4b do MG15 de ponta a
    // ponta, com contexto suficiente para conferir os numeros do plano:
    //
    //   - T1 e T2 aprovados deixam c71, c52 e c04 com historico positivo;
    //   - T3 e uma falha de infraestrutura e nao pode gerar evento de credito;
    //   - T4b entrega c52, c71 e c86, cita apenas c71 e e rejeitado;
    //   - o credito inicial de T4b cai inteiro em c71, porque e o unico citado;
    //   - a auditoria remove um item por vez e so aprova quando c86 sai;
    //   - logo c86 e o item decisivo, c71 e inocentado e a falha e transferida.
    //
    // Utilidade esperada com prior 1/1: (s+1)/(s+f+2).
    // Antes: c71=(1+1)/(1+1+2)=0.500, c86=(0+1)/(0+0+2)=0.500,
    //        c52=c04=(1+1)/(1+1/3+2)=0.600.
    // Depois: c71=(1+1)/(1+0+2)=0.667, c86=(0+1)/(0+1+2)=0.333.
    using taskforge::memory::MemoryCreditEvent;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-t4b-full-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "t4b-full-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    CHECK(memory.configureCreditAudit(projectId, taskforge::Json::parse(
        R"({"creditAudit":{"enabled":true,"sampleRate":1.0,"repetitions":1}})")));
    auto* store = memory.store(projectId);
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(store != nullptr);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;

    auto makeClaim = [&](const std::string& claimKey) {
        const std::string subject = store->ensureNode(scope, "subject", "entity", "Task");
        const std::string object = store->ensureNode(
            scope, "object-" + claimKey, "entity", claimKey);
        CHECK(!subject.empty());
        CHECK(!object.empty());
        return store->recordEdge(
            scope, subject, object, "USES", taskforge::Json(), "", "", 0.8,
            "active", "claim", "", taskforge::Json::object(), "", claimKey);
    };
    const std::string c52 = makeClaim("claim:c52");
    const std::string c71 = makeClaim("claim:c71");
    const std::string c86 = makeClaim("claim:c86");
    const std::string c04 = makeClaim("claim:c04");
    CHECK(!c52.empty() && !c71.empty() && !c86.empty() && !c04.empty());

    auto seed = [&](const std::string& trace, const std::string& item,
                    double success, double failure, const std::string& origin) {
        MemoryCreditEvent event;
        event.traceId = trace;
        event.itemKey = item;
        event.taskType = "class";
        event.kind = "citation";
        event.origin = origin;
        event.deltaSuccess = success;
        event.deltaFailure = failure;
        CHECK(telemetry->recordCreditEvents(scope, {event}));
    };
    // T1/T2: historico positivo de c71 e um sucesso + um terco de falha em
    // c52/c04, exatamente os numeros usados pelo plano para o cenario T4b.
    seed("t1", "claim:c71", 1.0, 0.0, "t1");
    seed("t2-c52", "claim:c52", 1.0, 1.0 / 3.0, "t2");
    seed("t2-c04", "claim:c04", 1.0, 1.0 / 3.0, "t2");
    // T3: falha de infraestrutura nao passa por recordValidation, portanto
    // nenhum evento de c99 pode existir no livro.
    CHECK(telemetry->utilityFor(scope, "claim:c99", "class").value("events", -1LL) == 0);

    taskforge::memory::MemoryEpisodeRecord episode;
    episode.scopeId = scope;
    episode.runId = "run-t4b";
    episode.nodeId = "node-t4b";
    episode.kind = "task";
    episode.content = "T4b";
    episode.taskType = "class";
    episode.outcome = "failure";
    const std::string episodeId = telemetry->recordEpisode(episode);
    CHECK(!episodeId.empty());
    CHECK(telemetry->recordHit(scope, "run-t4b", "node-t4b", c52, "fact",
                                true, false, "failure"));
    CHECK(telemetry->recordHit(scope, "run-t4b", "node-t4b", c71, "fact",
                                true, true, "failure"));
    CHECK(telemetry->recordHit(scope, "run-t4b", "node-t4b", c86, "fact",
                                true, false, "failure"));
    MemoryValidationRecord validation;
    validation.scopeId = scope;
    validation.runId = "run-t4b";
    validation.nodeId = "node-t4b";
    validation.episodeId = episodeId;
    validation.validatorId = "v1";
    validation.ok = false;
    CHECK(!memory.recordValidation(projectId, validation, false).empty());

    const double before52 = telemetry->utilityFor(scope, "claim:c52", "class")
        .value("utility", 0.0);
    const double before71 = telemetry->utilityFor(scope, "claim:c71", "class")
        .value("utility", 0.0);
    const double before86 = telemetry->utilityFor(scope, "claim:c86", "class")
        .value("utility", 0.0);
    const double before04 = telemetry->utilityFor(scope, "claim:c04", "class")
        .value("utility", 0.0);
    CHECK(std::abs(before52 - 0.6) < 1e-9);
    CHECK(std::abs(before04 - 0.6) < 1e-9);
    CHECK(std::abs(before71 - 0.5) < 1e-9);
    CHECK(std::abs(before86 - 0.5) < 1e-9);

    const long long versionBeforeAudit = store->knowledgeVersion();
    const taskforge::Json request = taskforge::Json::parse(R"({
        "traceId":"run-t4b",
        "taskType":"class",
        "validator":"v1",
        "weight":1.0,
        "delivered":["claim:c52","claim:c71","claim:c86"],
        "cited":["claim:c71"],
        "repetitions":1,
        "arms":[
            {"kind":"baseline","ok":false},
            {"kind":"no_memory","ok":true},
            {"kind":"ablate","items":["claim:c52"],"ok":false},
            {"kind":"ablate","items":["claim:c71"],"ok":false},
            {"kind":"ablate","items":["claim:c86"],"ok":true}
        ]
    })");
    const auto audit = memory.runCreditAudit(projectId, request);
    CHECK(audit.value("ok", false));
    CHECK(audit.value("status", std::string()) == "applied");
    CHECK(audit["decisive"].size() == 1);
    CHECK(audit["decisive"][0].get<std::string>() == "claim:c86");
    CHECK(store->knowledgeVersion() == versionBeforeAudit);

    const double after71 = telemetry->utilityFor(scope, "claim:c71", "class")
        .value("utility", 0.0);
    const double after86 = telemetry->utilityFor(scope, "claim:c86", "class")
        .value("utility", 0.0);
    const double after52 = telemetry->utilityFor(scope, "claim:c52", "class")
        .value("utility", 0.0);
    const double after04 = telemetry->utilityFor(scope, "claim:c04", "class")
        .value("utility", 0.0);
    CHECK(std::abs(after71 - 2.0 / 3.0) < 1e-9);
    CHECK(std::abs(after86 - 1.0 / 3.0) < 1e-9);
    CHECK(std::abs(after52 - 0.6) < 1e-9);
    CHECK(std::abs(after04 - 0.6) < 1e-9);
    const long long eventsAfterFirst = telemetry->creditSummary(scope)
        .value("events", 0LL);

    // F5-T2: repetir a mesma auditoria nao duplica eventos nem muda a utilidade.
    const auto again = memory.runCreditAudit(projectId, request);
    CHECK(again.value("ok", false));
    CHECK(telemetry->creditSummary(scope).value("events", 0LL) == eventsAfterFirst);
    CHECK(std::abs(telemetry->utilityFor(scope, "claim:c71", "class")
        .value("utility", 0.0) - 2.0 / 3.0) < 1e-9);

    // F5-T3: se o braco sem memoria tambem falha, ninguem recebe culpa.
    const auto noMemoryFails = memory.runCreditAudit(projectId, taskforge::Json{
        {"traceId", "run-t4b-no-memory"},
        {"taskType", "class"},
        {"delivered", request["delivered"]},
        {"cited", request["cited"]},
        {"repetitions", 1},
        {"arms", taskforge::Json::parse(R"([
            {"kind":"baseline","ok":false},
            {"kind":"no_memory","ok":false},
            {"kind":"ablate","items":["claim:c86"],"ok":true}
        ])")}});
    CHECK(noMemoryFails.value("status", std::string()) == "no_adjustment");
    CHECK(telemetry->creditSummary(scope).value("events", 0LL) == eventsAfterFirst);

    // F5-T4: uma inversao em duas repeticoes e instavel, logo inconclusiva.
    const auto unstable = memory.runCreditAudit(projectId, taskforge::Json{
        {"traceId", "run-t4b-unstable"},
        {"taskType", "class"},
        {"delivered", request["delivered"]},
        {"cited", request["cited"]},
        {"repetitions", 2},
        {"arms", taskforge::Json::parse(R"([
            {"kind":"baseline","ok":false},
            {"kind":"no_memory","ok":true},
            {"kind":"ablate","items":["claim:c86"],"ok":true},
            {"kind":"ablate","items":["claim:c86"],"ok":false}
        ])")}});
    CHECK(unstable.value("status", std::string()) == "inconclusive");
    CHECK(telemetry->creditSummary(scope).value("events", 0LL) == eventsAfterFirst);

    // F5-T5: falha de infraestrutura em uma reexecucao tambem e inconclusiva.
    const auto infra = memory.runCreditAudit(projectId, taskforge::Json{
        {"traceId", "run-t4b-infra"},
        {"taskType", "class"},
        {"delivered", request["delivered"]},
        {"cited", request["cited"]},
        {"repetitions", 1},
        {"arms", taskforge::Json::parse(R"([
            {"kind":"baseline","ok":false},
            {"kind":"ablate","items":["claim:c86"],"ok":true,"infra":true}
        ])")}});
    CHECK(infra.value("status", std::string()) == "inconclusive");
    CHECK(infra.value("reason", std::string()) == "infra_failure");
    CHECK(telemetry->creditSummary(scope).value("events", 0LL) == eventsAfterFirst);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_keeps_task_classes_independent) {
    using taskforge::memory::MemoryCreditEvent;
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-task-class-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "task-class-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    auto credit = [&](const std::string& trace, const std::string& taskType,
                      double success, double failure) {
        MemoryCreditEvent event;
        event.traceId = trace;
        event.itemKey = "claim:multi";
        event.taskType = taskType;
        event.kind = "citation";
        event.origin = trace;
        event.deltaSuccess = success;
        event.deltaFailure = failure;
        CHECK(telemetry->recordCreditEvents(scope, {event}));
    };
    credit("night-1", "night", 1.0, 0.0);
    credit("morning-1", "morning", 0.0, 1.0);
    const auto night = telemetry->utilityFor(scope, "claim:multi", "night");
    const auto morning = telemetry->utilityFor(scope, "claim:multi", "morning");
    CHECK(std::abs(night.value("utility", 0.0) - 2.0 / 3.0) < 1e-9);
    CHECK(std::abs(morning.value("utility", 0.0) - 1.0 / 3.0) < 1e-9);
    credit("morning-2", "morning", 0.0, 1.0);
    CHECK(std::abs(telemetry->utilityFor(scope, "claim:multi", "night")
        .value("utility", 0.0) - 2.0 / 3.0) < 1e-9);
    CHECK(std::abs(telemetry->utilityFor(scope, "claim:multi", "morning")
        .value("utility", 0.0) - 0.25) < 1e-9);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_legacy_seed_is_idempotent) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-legacy-seed-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "legacy-seed-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    auto* store = memory.store(projectId);
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(store != nullptr);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    const std::string subject = store->ensureNode(scope, "seed-subject", "entity", "S");
    const std::string object = store->ensureNode(scope, "seed-object", "entity", "O");
    const std::string edge = store->recordEdge(
        scope, subject, object, "USES", taskforge::Json(), "", "", 0.8, "active",
        "claim", "", taskforge::Json::object(), "", "claim:seed");
    CHECK(!edge.empty());
    CHECK(store->reinforceFromHits(scope, {edge}, "success"));
    CHECK(store->reinforceFromHits(scope, {edge}, "success"));
    CHECK(store->reinforceFromHits(scope, {edge}, "failure"));
    const auto first = memory.seedLegacyCredit(projectId);
    CHECK(first.value("ok", false));
    CHECK(first.value("alreadySeeded", true) == false);
    CHECK(first.value("events", 0LL) == 1);
    const auto utility = telemetry->utilityFor(scope, "claim:seed", "*");
    CHECK(utility.value("events", 0LL) == 1);
    CHECK(utility.value("s", 0.0) == 2.0);
    CHECK(utility.value("f", 0.0) == 1.0);
    const auto second = memory.seedLegacyCredit(projectId);
    CHECK(second.value("ok", false));
    CHECK(second.value("alreadySeeded", false));
    CHECK(second.value("events", -1LL) == 0);
    CHECK(telemetry->creditSummary(scope).value("events", 0LL) == 1);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_caps_ten_approvals_per_origin) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-origin-cap-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "origin-cap-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    const std::string lesson = memory.recordLesson(
        projectId, "class", "t", "regra limitada por origem");
    CHECK(!lesson.empty());

    auto approve = [&](const std::string& runId, int index) {
        const std::string nodeId = "node-" + runId + "-" + std::to_string(index);
        const std::string traceId = "trace-" + runId + "-" + std::to_string(index);
        MemoryTraceRecord trace;
        trace.traceId = traceId;
        trace.scopeId = scope;
        trace.runId = runId;
        trace.nodeId = nodeId;
        trace.taskType = "class";
        trace.outcome = "success";
        CHECK(telemetry->appendTrace(trace, taskforge::Json{{"kind", "test"}}));
        taskforge::memory::MemoryEpisodeRecord episode;
        episode.scopeId = scope;
        episode.runId = runId;
        episode.nodeId = nodeId;
        episode.kind = "task";
        episode.content = "cap";
        episode.taskType = "class";
        episode.outcome = "success";
        const std::string episodeId = telemetry->recordEpisode(episode);
        CHECK(!episodeId.empty());
        CHECK(telemetry->recordHit(scope, runId, nodeId, lesson, "lesson",
                                    true, true, "success"));
        MemoryValidationRecord validation;
        validation.scopeId = scope;
        validation.runId = runId;
        validation.nodeId = nodeId;
        validation.episodeId = episodeId;
        validation.validatorId = "v1";
        validation.ok = true;
        CHECK(!memory.recordValidation(projectId, validation, false).empty());
    };
    for (int i = 0; i < 10; ++i) approve("run-cap", i);
    const auto cap = telemetry->utilityFor(scope, "lesson:" + lesson, "class");
    CHECK(std::abs(cap.value("s", 0.0) - 1.0) < 1e-9);
    const auto summary = telemetry->creditSummary(scope);
    CHECK(summary.value("events", 0LL) == 10);
    CHECK(summary.value("capped", 0LL) == 9);
    const std::string since = "2000-01-01T00:00:00Z";
    CHECK(std::abs(telemetry->creditTotalForOrigin(
        scope, "lesson:" + lesson, "class", "run-cap", since) - 1.0) < 1e-9);
    approve("run-other", 0);
    CHECK(std::abs(telemetry->utilityFor(scope, "lesson:" + lesson, "class")
        .value("s", 0.0) - 2.0) < 1e-9);
    CHECK(std::abs(telemetry->creditTotalForOrigin(
        scope, "lesson:" + lesson, "class", "run-other", since) - 1.0) < 1e-9);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_rekey_old_edge_joins_new_claim) {
    using taskforge::memory::MemoryCreditEvent;
    using taskforge::memory::MemoryEdgeRecord;
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-rekey-old-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "rekey-old-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    auto* store = memory.store(projectId);
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(store != nullptr);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    const std::string subject = store->ensureNode(scope, "old-subject", "entity", "S");
    const std::string object = store->ensureNode(scope, "old-object", "entity", "O");
    // Primeiro estado: predicado desconhecido deixa a aresta sem claim_key e
    // com claimKeyStatus=uncomputable. Esse e o caso das arestas antigas.
    const std::string oldEdge = store->recordEdge(
        scope, subject, object, "UNKNOWN_REL", taskforge::Json(), "2026-01-01", "",
        0.8, "active", "claim", "", taskforge::Json::object(), "");
    CHECK(!oldEdge.empty());
    MemoryEdgeRecord before;
    CHECK(store->getEdge(scope, oldEdge, before));
    CHECK(before.claimKey.empty());
    // Backfill posterior: mesma aresta, agora com claim_key explicito.
    const std::string backfilled = store->recordEdge(
        scope, subject, object, "UNKNOWN_REL", taskforge::Json(), "2026-01-01", "",
        0.8, "active", "claim", "", taskforge::Json::object(), "", "claim:joined");
    CHECK(backfilled == oldEdge);
    MemoryEdgeRecord after;
    CHECK(store->getEdge(scope, oldEdge, after));
    CHECK(after.claimKey == "claim:joined");

    MemoryCreditEvent oldSame;
    oldSame.traceId = "same-trace";
    oldSame.itemKey = "edge:" + oldEdge;
    oldSame.taskType = "class";
    oldSame.kind = "citation";
    oldSame.deltaSuccess = 0.5;
    MemoryCreditEvent newSame;
    newSame.traceId = "same-trace";
    newSame.itemKey = "claim:joined";
    newSame.taskType = "class";
    newSame.kind = "citation";
    newSame.deltaSuccess = 0.25;
    MemoryCreditEvent oldOnly;
    oldOnly.traceId = "old-only";
    oldOnly.itemKey = "edge:" + oldEdge;
    oldOnly.taskType = "class";
    oldOnly.kind = "citation";
    oldOnly.deltaFailure = 1.0;
    CHECK(telemetry->recordCreditEvents(scope, {oldSame, newSame, oldOnly}));

    const auto rekey = memory.rekeyCreditItems(projectId);
    CHECK(rekey.value("ok", false));
    CHECK(rekey.value("moved", 0LL) == 2);
    const auto joined = telemetry->utilityFor(scope, "claim:joined", "class");
    CHECK(joined.value("events", 0LL) == 2);
    CHECK(std::abs(joined.value("s", 0.0) - 0.75) < 1e-9);
    CHECK(std::abs(joined.value("f", 0.0) - 1.0) < 1e-9);
    CHECK(telemetry->utilityFor(scope, "edge:" + oldEdge, "class")
        .value("events", -1LL) == 0);
    const auto summary = telemetry->creditSummary(scope);
    CHECK(summary.value("events", 0LL) == 2);
    CHECK(std::abs(summary.value("success", 0.0) - 0.75) < 1e-9);
    CHECK(std::abs(summary.value("failure", 0.0) - 1.0) < 1e-9);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_purge_removes_forgotten_item_events) {
    using taskforge::memory::MemoryCreditEvent;
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-credit-purge-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:credit-purge-test";
    std::string error;
    MemoryStore store((root / "telemetry.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "credit-purge-test"));
    MemoryCreditEvent event;
    event.traceId = "trace-purge";
    event.itemKey = "claim:purge";
    event.taskType = "class";
    event.kind = "citation";
    event.deltaFailure = 1.0;
    CHECK(store.recordCreditEvents(scope, {event}));
    CHECK(store.creditSummary(scope).value("events", 0LL) == 1);
    CHECK(store.utilityFor(scope, "claim:purge", "class").value("events", 0LL) == 1);
    CHECK(store.purgeTelemetry(
        scope, taskforge::Json{{"creditKeys", taskforge::Json::array({"claim:purge"})}}
                   .dump(),
        error));
    CHECK(store.utilityFor(scope, "claim:purge", "class").value("events", -1LL) == 0);
    CHECK(store.creditSummary(scope).value("events", 0LL) == 0);
    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_validator_gate_bootstrap_and_suspension) {
    using taskforge::memory::MemoryPlaybookRecord;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-validator-gate-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    auto& memory = MemoryService::getInstance();

    auto scenario = [&](const std::string& projectId, int reviews,
                        int rejections) -> std::string {
        const fs::path dir = root / projectId;
        fs::create_directories(dir, ec);
        memory.closeProject(projectId);
        CHECK(memory.configure(projectId, true, (dir / "memory.db").string()));
        CHECK(memory.configureTelemetry(projectId, (dir / "telemetry.db").string()));
        CHECK(memory.configureCreditAudit(projectId, taskforge::Json::parse(
            R"({"creditAudit":{"enabled":true,"minValidatorAudits":20,)"
            R"("maxValidatorDivergence":0.10}})")));
        for (int i = 0; i < reviews; ++i) {
            const auto audit = memory.recordValidatorAudit(projectId, taskforge::Json{
                {"validator", "v1"},
                {"traceId", "review-" + std::to_string(i)},
                {"reviewer", "human"},
                {"verdict", i < rejections ? "rejected" : "accepted"}});
            CHECK(audit.value("ok", false));
        }
        auto* store = memory.store(projectId);
        auto* telemetry = memory.telemetryStore(projectId);
        CHECK(store != nullptr);
        CHECK(telemetry != nullptr);
        const std::string scope = "project:" + projectId;
        // Tres execucoes aprovadas, com input_hash distinto, formam as
        // amostras do portao. O episodio atual e o quarto input.
        for (int i = 0; i < 3; ++i) {
            taskforge::memory::MemoryEpisodeRecord episode;
            episode.scopeId = scope;
            episode.runId = "run-prior-" + std::to_string(i);
            episode.nodeId = "node-prior-" + std::to_string(i);
            episode.kind = "task";
            episode.content = "prior";
            episode.taskType = "class";
            episode.outcome = "success";
            episode.inputHash = "input-" + std::to_string(i);
            const std::string episodeId = telemetry->recordEpisode(episode);
            CHECK(!episodeId.empty());
            MemoryValidationRecord validation;
            validation.scopeId = scope;
            validation.runId = episode.runId;
            validation.nodeId = episode.nodeId;
            validation.episodeId = episodeId;
            validation.validatorId = "v1";
            validation.validatorVersion = "1";
            validation.ok = true;
            CHECK(!telemetry->recordValidation(validation).empty());
        }
        taskforge::memory::MemoryEpisodeRecord current;
        current.scopeId = scope;
        current.runId = "run-current";
        current.nodeId = "node-current";
        current.kind = "task";
        current.content = "current";
        current.taskType = "class";
        current.outcome = "success";
        current.inputHash = "input-current";
        const std::string currentId = telemetry->recordEpisode(current);
        CHECK(!currentId.empty());
        const std::string playbook = store->recordPlaybook(
            scope, "class", "playbook de teste", taskforge::Json::array(),
            taskforge::Json::object(), 0.5, "candidate", currentId);
        CHECK(!playbook.empty());
        MemoryValidationRecord validation;
        validation.scopeId = scope;
        validation.runId = "run-current";
        validation.nodeId = "node-current";
        validation.episodeId = currentId;
        validation.validatorId = "v1";
        validation.validatorVersion = "1";
        validation.ok = true;
        CHECK(!memory.recordValidation(projectId, validation, false).empty());
        for (const auto& record : store->listPlaybooks(scope, "class", "", 20)) {
            if (record.id == playbook) return record.status;
        }
        return "";
    };

    // F5-T23: validador novo (0 revisoes) nao promove.
    CHECK(scenario("gate-bootstrap", 0, 0) == "candidate");
    // Divergencia 0,15 > 0,10 suspende a promocao automatica.
    CHECK(scenario("gate-suspended", 20, 3) == "candidate");
    // Divergencia 0,05 permite promover com peso 0,95.
    CHECK(scenario("gate-allowed", 20, 1) == "active");
    CHECK(std::abs(memory.validatorWeight("gate-allowed", "v1") - 0.95) < 1e-9);
    memory.closeProject("gate-bootstrap");
    memory.closeProject("gate-suspended");
    memory.closeProject("gate-allowed");
    fs::remove_all(root, ec);
}

TEST(memory_credit_adjusted_outcomes_ignore_reattributed_rejection) {
    using taskforge::memory::MemoryCreditAuditRecord;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-adjusted-outcomes-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "adjusted-outcomes-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;

    MemoryTraceRecord trace;
    trace.traceId = "trace-innocent";
    trace.scopeId = scope;
    trace.runId = "run-innocent";
    trace.nodeId = "node-innocent";
    trace.taskType = "class";
    trace.outcome = "failure";
    CHECK(telemetry->appendTrace(trace, taskforge::Json{{"kind", "test"}}));
    taskforge::memory::MemoryEpisodeRecord failedEpisode;
    failedEpisode.scopeId = scope;
    failedEpisode.runId = "run-innocent";
    failedEpisode.nodeId = "node-innocent";
    failedEpisode.kind = "task";
    failedEpisode.content = "innocent";
    failedEpisode.taskType = "class";
    failedEpisode.outcome = "failure";
    const std::string failedId = telemetry->recordEpisode(failedEpisode);
    CHECK(!failedId.empty());
    MemoryValidationRecord failed;
    failed.scopeId = scope;
    failed.runId = "run-innocent";
    failed.nodeId = "node-innocent";
    failed.episodeId = failedId;
    failed.validatorId = "v1";
    failed.ok = false;
    CHECK(!telemetry->recordValidation(failed).empty());
    CHECK(telemetry->validationOutcomes(scope, "class", 10).size() == 1);
    CHECK(telemetry->validationOutcomes(scope, "class", 10)[0] == false);

    MemoryCreditAuditRecord audit;
    audit.id = "credit-audit:trace-innocent";
    audit.scopeId = scope;
    audit.traceId = "trace-innocent";
    audit.status = "applied";
    audit.reason = "single_reversal";
    CHECK(telemetry->saveCreditAudit(audit));
    CHECK(telemetry->validationOutcomesAdjusted(scope, "class", 10).empty());

    taskforge::memory::MemoryEpisodeRecord okEpisode;
    okEpisode.scopeId = scope;
    okEpisode.runId = "run-ok";
    okEpisode.nodeId = "node-ok";
    okEpisode.kind = "task";
    okEpisode.content = "ok";
    okEpisode.taskType = "class";
    okEpisode.outcome = "success";
    const std::string okId = telemetry->recordEpisode(okEpisode);
    CHECK(!okId.empty());
    MemoryValidationRecord ok;
    ok.scopeId = scope;
    ok.runId = "run-ok";
    ok.nodeId = "node-ok";
    ok.episodeId = okId;
    ok.validatorId = "v1";
    ok.ok = true;
    CHECK(!telemetry->recordValidation(ok).empty());
    const auto adjusted = telemetry->validationOutcomesAdjusted(scope, "class", 10);
    CHECK(adjusted.size() == 1);
    CHECK(adjusted[0] == true);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_credit_suspect_without_audit_keeps_utility) {
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-suspect-no-audit-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "suspect-no-audit-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(memory.configureTelemetry(projectId, (root / "telemetry.db").string()));
    CHECK(memory.configureCreditAudit(projectId, taskforge::Json::parse(
        R"({"creditAudit":{"enabled":true,"sampleRate":0.0,)"
        R"("minSuspectRejections":99}})")));
    const std::string lesson = memory.recordLesson(
        projectId, "class", "t", "item suspeito sem auditoria");
    CHECK(!lesson.empty());
    auto* telemetry = memory.telemetryStore(projectId);
    CHECK(telemetry != nullptr);
    const std::string scope = "project:" + projectId;
    taskforge::memory::MemoryEpisodeRecord episode;
    episode.scopeId = scope;
    episode.runId = "run-suspect";
    episode.nodeId = "node-suspect";
    episode.kind = "task";
    episode.content = "suspect";
    episode.taskType = "class";
    episode.outcome = "failure";
    const std::string episodeId = telemetry->recordEpisode(episode);
    CHECK(!episodeId.empty());
    CHECK(telemetry->recordHit(scope, "run-suspect", "node-suspect", lesson, "lesson",
                                true, false, "failure"));
    MemoryValidationRecord validation;
    validation.scopeId = scope;
    validation.runId = "run-suspect";
    validation.nodeId = "node-suspect";
    validation.episodeId = episodeId;
    validation.validatorId = "v1";
    validation.ok = false;
    CHECK(!memory.recordValidation(projectId, validation, false).empty());
    const auto before = telemetry->utilityFor(scope, "lesson:" + lesson, "class");
    CHECK(std::abs(before.value("utility", 0.0) - 1.0 / 3.0) < 1e-9);
    const auto audit = memory.auditCredit(projectId);
    CHECK(audit.value("ok", false));
    CHECK(audit.value("selected", -1LL) == 0);
    CHECK(audit.value("sampledOut", 0LL) == 1);
    CHECK(telemetry->getCreditAudit(scope, "run-suspect").empty());
    const auto after = telemetry->utilityFor(scope, "lesson:" + lesson, "class");
    CHECK(std::abs(after.value("utility", 0.0) - before.value("utility", 0.0)) < 1e-9);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_utility_config_parses_ledger_source) {
    using taskforge::memory::MemoryService;
    auto& memory = MemoryService::getInstance();
    const std::string projectId = "utility-config-test";
    const auto raw = taskforge::Json::parse(
        R"({"utility":{"source":"ledger","prior":{"a":2,"b":3},)"
        R"("maxCreditPerOrigin":1.5,"originWindowDays":14}})");
    CHECK(memory.configureUtility(projectId, raw));
    const auto config = memory.utilityConfig(projectId);
    CHECK(config.source == "ledger");
    CHECK(config.priorA == 2.0);
    CHECK(config.priorB == 3.0);
    CHECK(config.maxCreditPerOrigin == 1.5);
    CHECK(config.originWindowDays == 14);
    memory.closeProject(projectId);
}

TEST(memory_credit_events_are_idempotent_and_aggregate) {
    using taskforge::memory::MemoryCreditEvent;
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-credit-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:credit-test";
    std::string error;
    MemoryStore store((root / "telemetry.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "credit-test"));
    std::vector<MemoryCreditEvent> events;
    MemoryCreditEvent first;
    first.traceId = "trace-1";
    first.itemKey = "claim:c1";
    first.taskType = "t";
    first.kind = "citation";
    first.origin = "origin-1";
    first.deltaSuccess = 0.5;
    MemoryCreditEvent second = first;
    second.traceId = "trace-2";
    second.deltaSuccess = 0.25;
    events.push_back(first);
    events.push_back(second);
    CHECK(store.recordCreditEvents(scope, events));
    CHECK(std::abs(store.creditTotalForOrigin(scope, "claim:c1", "t",
                                              "origin-1", "") - 0.75) < 1e-9);
    const auto summary = store.creditSummary(scope);
    CHECK(summary.value("events", 0LL) == 2);
    CHECK(summary.value("items", 0LL) == 1);
    const auto utility = store.utilityFor(scope, "claim:c1", "t");
    CHECK(utility.value("source", std::string()) == "ledger");
    CHECK(utility.value("s", 0.0) == 0.75);
    CHECK(std::abs(utility.value("utility", 0.0) - (1.75 / 2.75)) < 1e-9);
    const std::string usageBefore = store.getMeta("usage_version");
    CHECK(store.recordCreditEvents(scope, events));
    CHECK(store.creditSummary(scope).value("events", 0LL) == 2);
    CHECK(store.getMeta("usage_version") == usageBefore);
    CHECK(store.rebuildItemUtility(scope));
    const auto rebuilt = store.creditSummary(scope);
    CHECK(rebuilt.value("events", 0LL) == summary.value("events", 0LL));
    CHECK(rebuilt.value("items", 0LL) == summary.value("items", 0LL));
    CHECK(std::abs(rebuilt.value("success", 0.0) - summary.value("success", 0.0)) < 1e-9);
    CHECK(std::abs(store.utilityFor(scope, "claim:c1", "t").value("utility", 0.0) -
                   utility.value("utility", 0.0)) < 1e-9);
    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_trace_records_brief_and_searches_with_limits) {
    using taskforge::memory::MemoryBriefInfo;
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-trace-integration";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string projectId = "trace-integration";
    const std::string scope = "project:" + projectId;
    const fs::path memoryDb = root / "memory.db";
    const fs::path telemetryDb = root / "telemetry.db";
    std::string error;

    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, memoryDb.string()));
    CHECK(memory.configureTelemetry(projectId, telemetryDb.string()));
    CHECK(!memory.recordLesson(projectId, "ab", "trigger", "regra de contraste", "seed").empty());

    MemoryBriefInfo info;
    const std::string brief = memory.buildBrief(
        projectId, "item", {"ab"}, {}, 800, true, false, &info,
        "ab", "template", "run-trace-int", "node-trace-int");
    CHECK(!brief.empty());
    CHECK(memory.recordBriefHits(projectId, "run-trace-int", "node-trace-int", info));

    for (int i = 0; i < 9; ++i) {
        std::vector<taskforge::memory::MemoryHitRef> hits;
        memory.searchContext(projectId, "contraste", 10, {"ab"}, &hits,
                             "run-trace-int", "node-trace-int");
    }
    CHECK(memory.closeTrace(projectId, "run-trace-int", "node-trace-int", "success",
                            "model-x", "default", true));

    const auto trace = memory.getTrace(projectId, "run-trace-int", "node-trace-int");
    CHECK(trace.value("traceId", std::string()).size() > 0);
    CHECK(trace["steps"].size() == 8);
    CHECK(trace.value("truncatedSteps", 0LL) == 2);
    CHECK(trace["steps"][0].value("kind", std::string()) == "brief");
    CHECK(trace["steps"][1].value("kind", std::string()) == "search");
    CHECK(!trace["steps"][0]["candidates"].empty());
    CHECK(!trace["delivered"].empty());
    CHECK(trace.value("knowledgeVersion", 0LL) > 0);
    CHECK(trace.value("taskType", std::string()) == "ab");

    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_sources_segment_ids_and_exclusions_are_deterministic) {
    using taskforge::memory::MemorySources;

    const std::string markdown = "# Titulo\n\nPrimeiro paragrafo.\n\n## Secao\n\nSegundo paragrafo.";
    const auto markdownA = MemorySources::segment(markdown, "markdown");
    const auto markdownB = MemorySources::segment(markdown, "markdown");
    CHECK(markdownA.size() >= 3);
    CHECK(markdownA.size() == markdownB.size());
    for (size_t i = 0; i < markdownA.size(); ++i) {
        CHECK(markdownA[i].text == markdownB[i].text);
        CHECK(markdownA[i].start == markdownB[i].start);
        CHECK(markdownA[i].end == markdownB[i].end);
    }

    const std::string code =
        "int alpha() {\n  return 1;\n}\n\n"
        "int beta() {\n  return 2;\n}\n\n"
        "class Gamma {\n public:\n  int value = 3;\n};\n";
    const auto codePassages = MemorySources::segment(code, "code");
    CHECK(codePassages.size() >= 2);
    CHECK(codePassages[0].text.find("alpha") != std::string::npos);

    std::string longText;
    for (int i = 0; i < 60; ++i) longText += "linha de texto com conteudo suficiente. ";
    const auto textPassages = MemorySources::segment(longText, "text");
    CHECK(textPassages.size() >= 2);
    CHECK(textPassages[1].start < textPassages[0].end);   // sobreposicao

    CHECK(MemorySources::kindForUri("docs/guia.md") == "markdown");
    CHECK(MemorySources::kindForUri("src/main.cpp") == "code");
    CHECK(MemorySources::kindForUri("notes.txt") == "text");
    CHECK(MemorySources::kindForUri("image.png").empty());
    CHECK(MemorySources::isExcluded("node_modules/pkg/a.md"));
    CHECK(MemorySources::isExcluded(".git/config"));
    CHECK(MemorySources::isExcluded(".arestrix/memory/memory.db"));
    CHECK(MemorySources::isExcluded(".workspace/memory/a.md"));
    CHECK(!MemorySources::isExcluded("docs/guia.md"));

    const std::string sourceId = MemorySources::sourceId("project:s", "docs/guia.md", "hash-1");
    CHECK(sourceId == MemorySources::sourceId("project:s", "docs/guia.md", "hash-1"));
    CHECK(sourceId != MemorySources::sourceId("project:s", "docs/guia.md", "hash-2"));
    CHECK(MemorySources::passageId("hash-1", 0) == MemorySources::passageId("hash-1", 0));
    CHECK(MemorySources::passageId("hash-1", 0) != MemorySources::passageId("hash-1", 1));
}

TEST(memory_sources_ingest_versions_search_and_redacts_secrets) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-sources-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "docs", ec);
    const std::string projectId = "sources-integration";
    const fs::path memoryDb = root / "memory.db";
    const fs::path telemetryDb = root / "telemetry.db";
    std::string secret = "super";
    secret += "secret123456789";
    const fs::path guide = root / "docs" / "guide.md";
    {
        std::ofstream out(guide);
        out << "# Guia\n\nO contraste minimo e 4.5:1.\n\napi_key=" << secret << "\n";
    }

    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, memoryDb.string()));
    CHECK(memory.configureTelemetry(projectId, telemetryDb.string()));

    CHECK(memory.ingestSources(projectId, root.string(), {"docs/guide.md"}, 524288, 50) == 1);
    auto summary = memory.sourceSummary(projectId);
    CHECK(summary.value("sources", 0LL) == 1);
    CHECK(summary.value("passages", 0LL) >= 1);
    CHECK(memory.ingestSources(projectId, root.string(), {"docs/guide.md"}, 524288, 50) == 0);
    CHECK(memory.sourceSummary(projectId).value("sources", 0LL) == 1);

    {
        std::ofstream out(guide, std::ios::app);
        out << "\n## Nova secao\n\nTexto novo sobre sombras.\n";
    }
    CHECK(memory.ingestSources(projectId, root.string(), {"docs/guide.md"}, 524288, 50) == 1);
    summary = memory.sourceSummary(projectId);
    CHECK(summary.value("sources", 0LL) == 1);
    CHECK(summary.value("supersededSources", 0LL) == 1);
    CHECK(summary.value("supersededPassages", 0LL) >= 1);

    std::vector<taskforge::memory::MemoryHitRef> hits;
    const std::string found = memory.searchContext(projectId, "contraste minimo", 10, {},
                                                   &hits, "run-src", "node-src");
    CHECK(found.find("[MEMO:psg:") != std::string::npos);
    CHECK(!hits.empty());
    CHECK(hits[0].kind == "passage");
    memory.recordConsultedHits(projectId, "run-src", "node-src", hits);
    memory.markHitsUsed(projectId, "run-src", "node-src", {hits[0].id});
    CHECK(memory.hitSummary(projectId).value("used", 0LL) >= 1);

    const std::string secretResult = memory.searchContext(projectId, secret, 10, {},
                                                          nullptr, "run-src-2", "node-src-2");
    CHECK(secretResult.find(secret) == std::string::npos);

    {
        taskforge::memory::MemoryStore store(memoryDb.string());
        std::string storeError;
        CHECK(store.open(storeError));
        const auto objects = store.embeddingObjects("project:" + projectId);
        CHECK(std::any_of(objects.begin(), objects.end(), [](const auto& object) {
            return object.objectType == "passage";
        }));
    }

    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_forget_source_retracts_claim_tombstones_and_queues_purge) {
    using taskforge::memory::MemoryPassageRecord;
    using taskforge::memory::MemorySourceRecord;
    using taskforge::memory::MemorySourceSelector;
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-forget-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:forget-test";
    std::string error;
    MemoryStore store((root / "memory.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "forget-test"));

    MemorySourceRecord source;
    source.scopeId = scope;
    source.uri = "docs/forget.md";
    source.contentHash = "hash-v1";
    source.kind = "text";
    source.size = 120;
    MemoryPassageRecord passage;
    passage.id = "psg_forget";
    passage.scopeId = scope;
    passage.ordinal = 1;
    passage.start = 0;
    passage.end = 120;
    passage.text = "O contraste minimo e 4.5:1 e o texto continua por mais alguns bytes "
                   "para permitir a janela de impressao digital.";
    passage.textHash = "passage-hash";
    passage.tokens = 30;
    size_t inserted = 0;
    const std::string sourceId = store.ingestSource(source, {passage}, &inserted, error);
    CHECK(!sourceId.empty());
    CHECK(inserted == 1);

    const std::string subject = store.resolveNode(scope, "Guia", "entity");
    const std::string object = store.resolveNode(scope, "4.5:1", "value");
    CHECK(!subject.empty() && !object.empty());
    const std::string edge = store.recordEdge(
        scope, subject, object, "HAS_VALUE", taskforge::Json{{"value", "4.5:1"}},
        "2026-01-01", "", 0.8, "active", "claim", "prop-forget",
        taskforge::Json{{"passageId", "psg_forget"}, {"sourceUri", "docs/forget.md"}});
    CHECK(!edge.empty());

    MemorySourceSelector selector;
    selector.sourceVersionId = sourceId;
    const auto erased = store.eraseSource(scope, selector, "test", "tester");
    CHECK(erased.ok);
    CHECK(erased.claimsRetracted == 1);
    CHECK(erased.passages == 1);
    CHECK(erased.jobs == 1);
    CHECK(store.sourceSummary(scope).value("passages", 0LL) == 0);
    CHECK(store.jobSummary(scope).value("pending", 0LL) == 1);
    CHECK(store.tombstoneSummary(scope).value("total", 0LL) >= 3);

    const auto again = store.eraseSource(scope, selector, "test", "tester");
    CHECK(again.ok);
    CHECK(again.claimsRetracted == 0);

    std::string ingestError;
    const std::string reingested = store.ingestSource(source, {passage}, &inserted, ingestError);
    CHECK(reingested.empty());
    CHECK(ingestError == "source_forgotten");
    const std::string allowed =
        store.ingestSource(source, {passage}, &inserted, ingestError, true);
    CHECK(!allowed.empty());
    CHECK(ingestError.empty());

    taskforge::memory::MemoryPurgeOptions purgeOptions;
    purgeOptions.keepAudit = true;
    purgeOptions.vacuum = false;
    purgeOptions.dropTombstones = false;
    CHECK(store.purge(scope, purgeOptions));
    CHECK(store.tombstoneSummary(scope).value("total", 0LL) >= 1);
    purgeOptions.dropTombstones = true;
    CHECK(store.purge(scope, purgeOptions));
    CHECK(store.tombstoneSummary(scope).value("total", 0LL) == 0);

    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_prefix_epoch_publish_and_removed_since) {
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-prefix-epoch-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:prefix-epoch-test";
    std::string error;
    MemoryStore store((root / "memory.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "prefix-epoch-test"));
    long long epoch = 0;
    CHECK(store.publishPrefixEpoch(scope, "code|geral", "hash-a", "[\"a\"]", &epoch));
    CHECK(epoch == 1);
    CHECK(store.publishPrefixEpoch(scope, "code|geral", "hash-b", "[\"a\",\"b\"]", &epoch));
    CHECK(epoch == 2);
    CHECK(store.latestPrefixEpoch(scope, "code|geral") == 2);
    CHECK(store.listPrefixEpochs(scope, "code|geral", 10).size() == 2);

    const std::string subject = store.resolveNode(scope, "Guia", "entity");
    const std::string object = store.resolveNode(scope, "4.5:1", "value");
    const std::string edge = store.recordEdge(
        scope, subject, object, "MENTIONS", taskforge::Json::object(),
        "2026-01-01", "", 0.8, "active", "claim", "prefix-test");
    CHECK(!edge.empty());
    const long long start = store.currentRemovalSeq(scope);
    CHECK(store.invalidateEdge(edge, "2026-02-01T00:00:00Z", "test", "tester"));
    const auto removal = store.removedSince(scope, start, {{"edge", edge}});
    CHECK(removal.value("maxSeq", 0LL) > start);
    CHECK(removal["removed"].size() == 1);
    const auto unrelated = store.removedSince(scope, start, {{"edge", "other"}});
    CHECK(unrelated["removed"].empty());
    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_brief_exposes_stable_block_and_removal_snapshot) {
    using taskforge::memory::MemoryBriefInfo;
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-stable-prefix-test";
    const std::string projectId = "stable-prefix-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    CHECK(!memory.recordLesson(projectId, "code", "t", "regra estavel").empty());
    MemoryBriefInfo info;
    const std::string brief = memory.buildBrief(projectId, "pipeline", {"code"}, {}, 800,
                                                 true, false, &info, "code");
    CHECK(!brief.empty());
    CHECK(!info.stableBlock.empty());
    CHECK(info.stableBlock.find("regra estavel") != std::string::npos);
    CHECK(info.stableBlock.find("FATO") == std::string::npos);
    CHECK(!info.stableIds.empty());
    CHECK(info.removalSeqStart >= 0);
    MemoryBriefInfo second;
    const std::string stable = memory.buildStablePrefix(projectId, {"code"}, "code", 800, &second);
    CHECK(stable == info.stableBlock);
    CHECK(second.prefixIdentity == info.prefixIdentity);
    {
        taskforge::memory::MemoryStore other((root / "memory.db").string());
        std::string otherError;
        CHECK(other.open(otherError));
        CHECK(other.setWorking("project:" + projectId, "pipeline", "volatile",
                               taskforge::Json{{"score", 99}}));
        other.close();
    }
    MemoryBriefInfo afterVolatile;
    const std::string stableAfterVolatile =
        memory.buildStablePrefix(projectId, {"code"}, "code", 800, &afterVolatile);
    CHECK(stableAfterVolatile == info.stableBlock);
    CHECK(afterVolatile.prefixIdentity == info.prefixIdentity);
    const auto configured = memory.configurePrefixEpochs(
        projectId, taskforge::Json{{"enabled", true}, {"cacheTtlSeconds", 0},
                                   {"maxPending", 2}, {"minIntervalSeconds", 0}});
    CHECK(configured.value("enabled", false));
    CHECK(memory.prefixEpochConfig(projectId).maxPending == 2);
    const auto beforeEpochs = memory.prefixEpochs(projectId, "default", 10).size();
    CHECK(memory.maybePublishPrefixEpoch(projectId, "default", "skill", "template", 2, false));
    CHECK(memory.prefixEpochs(projectId, "default", 10).size() == beforeEpochs + 1);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_prefix_epoch_identity_and_stable_order) {
    using taskforge::memory::MemoryBriefInfo;
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-prefix-identity-test";
    const std::string projectId = "prefix-identity-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (root / "memory.db").string()));
    memory.configurePrefixEpochs(projectId, taskforge::Json{{"enabled", true}});
    CHECK(!memory.recordLesson(projectId, "code", "t", "regra beta").empty());
    CHECK(!memory.recordLesson(projectId, "code", "t", "regra alfa").empty());
    MemoryBriefInfo forward;
    const std::string stable =
        memory.buildStablePrefix(projectId, {"code"}, "code", 800, &forward);
    CHECK(!stable.empty());
    CHECK(std::is_sorted(forward.stableIds.begin(), forward.stableIds.end()));
    CHECK(stable.find("regra alfa") != std::string::npos);
    CHECK(stable.find("regra beta") != std::string::npos);
    MemoryBriefInfo rebuilt;
    CHECK(memory.buildStablePrefix(projectId, {"code"}, "code", 800, &rebuilt) == stable);
    CHECK(rebuilt.prefixIdentity == forward.prefixIdentity);

    const auto firstPublish = memory.publishPrefixEpoch(projectId, "code|code", "skill-a", "template");
    CHECK(firstPublish.value("created", false));
    const long long epoch = firstPublish.value("epoch", 0LL);
    CHECK(epoch > 0);
    const std::string firstIdentity = firstPublish.value("prefixIdentity", std::string());
    const auto sameContent = memory.publishPrefixEpoch(projectId, "code|code", "skill-b", "template");
    CHECK(!sameContent.value("created", true));
    CHECK(sameContent.value("epoch", 0LL) == epoch);
    CHECK(sameContent.value("prefixIdentity", std::string()) != firstIdentity);

    CHECK(!memory.recordLesson(projectId, "code", "t", "regra gama").empty());
    const auto epochsBefore = memory.prefixEpochs(projectId, "code|code", 10);
    CHECK(epochsBefore.size() == 1);
    CHECK(epochsBefore[0].value("epoch", 0LL) == epoch);
    MemoryBriefInfo waiting;
    const std::string stableBeforePublish =
        memory.buildStablePrefix(projectId, {"code"}, "code", 800, &waiting);
    CHECK(stableBeforePublish.find("regra gama") == std::string::npos);
    CHECK(waiting.prefixEpoch == epoch);
    MemoryBriefInfo waitingBrief;
    const std::string volatileBrief = memory.buildBrief(
        projectId, "pipeline", {"code"}, {}, 800, true, false, &waitingBrief, "code");
    CHECK(waitingBrief.stableBlock.find("regra gama") == std::string::npos);
    CHECK(volatileBrief.find("regra gama") != std::string::npos);
    const auto nextPublish = memory.publishPrefixEpoch(projectId, "code|code", "skill-b", "template");
    CHECK(nextPublish.value("created", false));
    CHECK(nextPublish.value("epoch", 0LL) == epoch + 1);
    MemoryBriefInfo afterPublish;
    const std::string stableAfterPublish =
        memory.buildStablePrefix(projectId, {"code"}, "code", 800, &afterPublish);
    CHECK(stableAfterPublish.find("regra gama") != std::string::npos);
    CHECK(afterPublish.prefixEpoch == epoch + 1);
    MemoryBriefInfo afterBrief;
    memory.buildBrief(projectId, "pipeline", {"code"}, {}, 800, true, false,
                      &afterBrief, "code");
    CHECK(afterBrief.stableBlock.find("regra gama") != std::string::npos);
    const auto epochsAfter = memory.prefixEpochs(projectId, "code|code", 10);
    CHECK(epochsAfter.size() == 2);
    bool hasGamma = false;
    for (const auto& id : epochsAfter[0]["itemIds"]) {
        const std::string lessonId = id.is_string() ? id.get<std::string>() : std::string();
        if (lessonId.empty()) continue;
        for (const auto& lesson : memory.getLessons(projectId, "code")) {
            if (lesson.id == lessonId && lesson.lessonRule == "regra gama") hasGamma = true;
        }
    }
    CHECK(hasGamma);
    memory.closeProject(projectId);
    fs::remove_all(root, ec);
}

TEST(memory_removal_redaction_covers_facets_paths_and_history) {
    std::string text =
        "brief [MEMO:lesson-1]\nsearch [MEMO:psg:abc]\npath [MEMO:path:xyz]\n"
        "facet [MEMO:facet-1]\nunrelated [MEMO:lesson-2]";
    taskforge::rt::redactMemoryMarkers(
        text, {"lesson-1", "psg:abc", "path:xyz", "facet-1"});
    CHECK(text.find("[MEMO:lesson-1]") == std::string::npos);
    CHECK(text.find("psg:abc") == std::string::npos);
    CHECK(text.find("path:xyz") == std::string::npos);
    CHECK(text.find("facet-1") == std::string::npos);
    CHECK(text.find("[item removido da memoria]") != std::string::npos);
    CHECK(text.find("[MEMO:lesson-2]") != std::string::npos);
}

TEST(memory_recompile_playbook_uses_surviving_lessons) {
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-recompile-playbook-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:recompile-playbook-test";
    std::string error;
    MemoryStore store((root / "memory.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "recompile-playbook-test"));
    CHECK(!store.recordLesson(scope, "design", "t1", "regra um").empty());
    CHECK(!store.recordLesson(scope, "design", "t2", "regra dois").empty());
    CHECK(!store.recordLesson(scope, "design", "t3", "regra tres").empty());
    const auto report = store.recompilePlaybook(scope, "design");
    CHECK(report.value("ok", false));
    CHECK(report.value("created", false));
    CHECK(!report.value("playbookId", std::string()).empty());
    const auto playbooks = store.listPlaybooks(scope, "design", "candidate", 10);
    CHECK(!playbooks.empty());
    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_forget_rolls_back_when_erasure_throws) {
    using taskforge::memory::MemoryPassageRecord;
    using taskforge::memory::MemorySourceRecord;
    using taskforge::memory::MemorySourceSelector;
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-forget-rollback-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:forget-rollback-test";
    std::string error;
    MemoryStore store((root / "memory.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "forget-rollback-test"));
    MemorySourceRecord source;
    source.scopeId = scope;
    source.uri = "docs/rollback.md";
    source.contentHash = "hash-rollback";
    source.kind = "text";
    MemoryPassageRecord passage;
    passage.id = "psg_rollback";
    passage.scopeId = scope;
    passage.ordinal = 1;
    passage.text = "Trecho para testar rollback da exclusao.";
    passage.textHash = "hash-rollback-passage";
    size_t inserted = 0;
    const std::string sourceId = store.ingestSource(source, {passage}, &inserted, error);
    CHECK(!sourceId.empty());
    const std::string subject = store.resolveNode(scope, "Guia", "entity");
    const std::string object = store.resolveNode(scope, "4.5:1", "value");
    const std::string edge = store.recordEdge(
        scope, subject, object, "HAS_VALUE", taskforge::Json{{"value", "4.5:1"}},
        "2026-01-01", "", 0.8, "active", "claim", "prop-rollback",
        taskforge::Json{{"passageId", "psg_rollback"}});
    CHECK(!edge.empty());

    store.setTestInterleaveHook([](const std::string& step) {
        if (step == "eraseSource:before_delete") {
            throw std::runtime_error("injected erase failure");
        }
    });
    MemorySourceSelector selector;
    selector.sourceVersionId = sourceId;
    bool threw = false;
    try {
        store.eraseSource(scope, selector, "test", "tester");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    CHECK(store.sourceSummary(scope).value("passages", 0LL) == 1);
    taskforge::memory::MemoryEdgeRecord record;
    CHECK(store.getEdge(scope, edge, record));
    CHECK(record.status == "active");
    CHECK(store.tombstoneSummary(scope).value("total", 0LL) == 0);
    store.setTestInterleaveHook({});
    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_job_lease_expires_and_can_be_reclaimed) {
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "arestrix-memory-job-lease-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:job-lease-test";
    std::string error;
    MemoryStore a((root / "memory.db").string());
    MemoryStore b((root / "memory.db").string());
    CHECK(a.open(error));
    CHECK(b.open(error));
    CHECK(a.ensureScope(scope, "project", "", "job-lease-test"));
    const std::string job = a.enqueueJob(scope, "purge_telemetry", taskforge::Json::object());
    CHECK(!job.empty());
    // Lease de 5s para nao flakar em runners lentos: o segundo worker precisa
    // enxergar o job ainda ocupado antes de esperar a expiracao.
    const auto first = a.claimJobs(scope, 1, "worker-a", 5);
    CHECK(first.size() == 1);
    const auto busy = b.claimJobs(scope, 1, "worker-b", 5);
    CHECK(busy.empty());
    std::this_thread::sleep_for(std::chrono::milliseconds(5200));
    const auto reclaimed = b.claimJobs(scope, 1, "worker-b", 1);
    CHECK(reclaimed.size() == 1);
    CHECK(reclaimed[0].id == job);
    CHECK(a.completeJob(job));
    CHECK(a.jobSummary(scope).value("done", 0LL) == 1);
    a.close();
    b.close();
    fs::remove_all(root, ec);
}

TEST(memory_forget_keeps_claim_with_surviving_source_version) {
    using taskforge::memory::MemoryPassageRecord;
    using taskforge::memory::MemorySourceRecord;
    using taskforge::memory::MemorySourceSelector;
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-forget-shared-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:forget-shared-test";
    std::string error;
    MemoryStore store((root / "memory.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "forget-shared-test"));

    auto ingest = [&](const std::string& sourceId, const std::string& passageId,
                      const std::string& hash) {
        MemorySourceRecord source;
        source.id = sourceId;
        source.scopeId = scope;
        source.uri = "docs/shared.md";
        source.contentHash = hash;
        source.kind = "text";
        MemoryPassageRecord passage;
        passage.id = passageId;
        passage.scopeId = scope;
        passage.ordinal = 1;
        passage.text = "Texto compartilhado da fonte " + sourceId;
        passage.textHash = hash + "-passage";
        size_t inserted = 0;
        return store.ingestSource(source, {passage}, &inserted, error);
    };
    const std::string v1 = ingest("src_v1", "psg_v1", "hash-v1");
    const std::string v2 = ingest("src_v2", "psg_v2", "hash-v2");
    CHECK(!v1.empty() && !v2.empty());

    const std::string subject = store.resolveNode(scope, "Guia", "entity");
    const std::string object = store.resolveNode(scope, "4.5:1", "value");
    const std::string edge = store.recordEdge(
        scope, subject, object, "HAS_VALUE", taskforge::Json{{"value", "4.5:1"}},
        "2026-01-01", "", 0.8, "active", "claim", "prop-shared",
        taskforge::Json{{"passageId", "psg_v1"}, {"sourceUri", "docs/shared.md"}});
    CHECK(!edge.empty());
    CHECK(store.recordLineage(scope, "edge", edge, "passage", "psg_v2"));

    MemorySourceSelector selector;
    selector.sourceVersionId = v1;
    const auto erased = store.eraseSource(scope, selector, "test", "tester");
    CHECK(erased.ok);
    CHECK(erased.claimsRetracted == 0);
    taskforge::memory::MemoryEdgeRecord record;
    CHECK(store.getEdge(scope, edge, record));
    CHECK(record.status == "active");

    selector.sourceVersionId = v2;
    const auto erased2 = store.eraseSource(scope, selector, "test", "tester");
    CHECK(erased2.ok);
    CHECK(erased2.claimsRetracted == 1);
    CHECK(store.getEdge(scope, edge, record));
    CHECK(record.status == "rejected");

    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_lineage_covers_agent_episode_and_playbook_inputs) {
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-lineage-complete-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:lineage-complete-test";
    std::string error;
    MemoryStore store((root / "memory.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "lineage-complete-test"));

    const std::string episode = store.recordEpisode(
        scope, "run-lineage", "node-lineage", "agent_success", "task", "episodio");
    CHECK(!episode.empty());

    const std::string proposalFromEpisode = store.recordProposal(
        scope, "fact", taskforge::Json{{"subject", "Alpha"}, {"predicate", "USES"},
                                       {"object", "Beta"}},
        episode, taskforge::Json::array(), 0.7);
    CHECK(!proposalFromEpisode.empty());

    const std::string proposalFromAgent = store.recordProposal(
        scope, "lesson",
        taskforge::Json{{"domain", "svg"}, {"triggerError", "sombra"},
                        {"lessonRule", "remover sombra"}},
        "", taskforge::Json::array({taskforge::Json{{"kind", "agent"}, {"node", "agent-1"}}}),
        0.6);
    CHECK(!proposalFromAgent.empty());

    const std::string playbook = store.recordPlaybook(
        scope, "svg", "Playbook de SVG",
        taskforge::Json::array({taskforge::Json{{"tool", "read"}}}),
        taskforge::Json::object(), 0.8, "candidate", "episode",
        taskforge::Json::array({taskforge::Json{{"kind", "episode"},
                                                {"episodeId", episode},
                                                {"outcome", "success"}}}),
        1, 0);
    CHECK(!playbook.empty());

    const std::string promotedLesson = store.recordLesson(
        scope, "svg", "sombra", "remover sombra", episode, "promotion");
    CHECK(!promotedLesson.empty());
    const std::string agentLesson = store.recordLesson(
        scope, "svg", "contraste", "garantir contraste", "seed", "agent");
    CHECK(!agentLesson.empty());

    const auto lineage = store.lineageSummary(scope);
    CHECK(lineage.value("links", 0LL) >= 5);
    CHECK(lineage.value("orphanEdges", 0LL) == 0);
    CHECK(lineage.value("orphanProposals", 0LL) == 0);
    CHECK(lineage.value("orphanPlaybooks", 0LL) == 0);
    CHECK(lineage.value("orphanFacets", 0LL) == 0);

    // Bancos antigos podem ter os objetos sem as linhas de linhagem. O
    // backfill precisa reconstruir as mesmas ligacoes a partir das colunas
    // de origem e do evidence_json.
    store.close();
    sqlite3* raw = nullptr;
    CHECK(sqlite3_open((root / "memory.db").string().c_str(), &raw) == SQLITE_OK);
    CHECK(sqlite3_exec(raw, "DELETE FROM memory_lineage", nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(raw);

    MemoryStore reopened((root / "memory.db").string());
    CHECK(reopened.open(error));
    const auto beforeBackfill = reopened.lineageSummary(scope);
    CHECK(beforeBackfill.value("links", 0LL) == 0);
    CHECK(beforeBackfill.value("orphanEdges", 0LL) > 0);
    taskforge::Json report;
    CHECK(reopened.backfillLineage(scope, &report) >= 5);
    const auto afterBackfill = reopened.lineageSummary(scope);
    CHECK(afterBackfill.value("orphanEdges", 0LL) == 0);
    CHECK(afterBackfill.value("orphanProposals", 0LL) == 0);
    CHECK(afterBackfill.value("orphanPlaybooks", 0LL) == 0);
    reopened.close();
    fs::remove_all(root, ec);
}

TEST(memory_purge_telemetry_redacts_episode_and_job_completes) {
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryPassageRecord;
    using taskforge::memory::MemorySourceRecord;
    using taskforge::memory::MemorySourceSelector;
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-telemetry-purge-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:telemetry-purge-test";
    std::string error;
    MemoryStore knowledge((root / "memory.db").string());
    MemoryStore telemetry((root / "telemetry.db").string());
    CHECK(knowledge.open(error));
    CHECK(telemetry.open(error));
    CHECK(knowledge.ensureScope(scope, "project", "", "telemetry-purge-test"));
    CHECK(telemetry.ensureScope(scope, "project", "", "telemetry-purge-test"));

    MemorySourceRecord source;
    source.scopeId = scope;
    source.uri = "docs/telemetry.md";
    source.contentHash = "hash-telemetry";
    source.kind = "text";
    source.size = 180;
    MemoryPassageRecord passage;
    passage.id = "psg_telemetry";
    passage.scopeId = scope;
    passage.ordinal = 1;
    passage.text = "Um trecho longo o bastante para gerar janelas de impressao digital e "
                   "permitir que a limpeza encontre uma copia literal no episodio de telemetria.";
    passage.textHash = "hash-telemetry-passage";
    size_t inserted = 0;
    const std::string sourceId = knowledge.ingestSource(source, {passage}, &inserted, error);
    CHECK(!sourceId.empty());

    MemorySourceSelector selector;
    selector.sourceVersionId = sourceId;
    CHECK(knowledge.eraseSource(scope, selector, "test", "tester").ok);
    const auto jobs = knowledge.claimJobs(scope, 1, "test-worker", 60);
    CHECK(jobs.size() == 1);
    CHECK(jobs[0].kind == "purge_telemetry");

    MemoryEpisodeRecord episode;
    episode.scopeId = scope;
    episode.runId = "run-telemetry";
    episode.nodeId = "node-telemetry";
    episode.kind = "run";
    episode.content = "Copia literal: " + passage.text;
    const std::string episodeId = telemetry.recordEpisode(episode);
    CHECK(!episodeId.empty());
    CHECK(telemetry.purgeTelemetry(scope, jobs[0].payloadJson, error));
    const auto redacted = telemetry.getEpisode(scope, episodeId);
    CHECK(redacted.value("content", std::string()) == "[apagado]");
    CHECK(knowledge.completeJob(jobs[0].id));
    CHECK(knowledge.jobSummary(scope).value("done", 0LL) == 1);

    knowledge.close();
    telemetry.close();
    fs::remove_all(root, ec);
}

TEST(memory_claim_extractor_validates_schema_quote_and_empty_list) {
    using taskforge::memory::ClaimExtractorConfig;
    using taskforge::memory::MemoryClaimExtractor;
    ClaimExtractorConfig config;
    config.maxItems = 3;
    const std::string passage = "O contraste minimo e 4.5:1.";
    std::string error;
    taskforge::Json diagnostics;

    const std::string valid = R"({"claims":[{"subject":"Guia","subject_type":"document","predicate":"HAS_VALUE","value":"4.5:1","unit":"ratio","polarity":"positive","valid_from":"2026-01-01","valid_to":"","lens":"ab","quote":"contraste minimo e 4.5:1"}]})";
    auto claims = MemoryClaimExtractor::parseResponse(valid, passage, config, error, &diagnostics);
    CHECK(error.empty());
    CHECK(claims.size() == 1);
    CHECK(claims[0].subject == "Guia");
    CHECK(claims[0].predicate == "HAS_VALUE");
    CHECK(claims[0].knownPredicate);
    CHECK(claims[0].quote == "contraste minimo e 4.5:1");
    CHECK(diagnostics.value("accepted", 0LL) == 1);

    const std::string invalidQuote = R"({"claims":[{"subject":"Guia","predicate":"HAS_VALUE","value":"9","quote":"nao existe"}]})";
    claims = MemoryClaimExtractor::parseResponse(invalidQuote, passage, config, error, &diagnostics);
    CHECK(claims.empty());
    CHECK(diagnostics.value("rejected", 0LL) == 1);

    const std::string invalidDate = R"({"claims":[{"subject":"Guia","predicate":"HAS_VALUE","value":"9","valid_from":"ontem","quote":"contraste minimo"}]})";
    CHECK(MemoryClaimExtractor::parseResponse(invalidDate, passage, config, error).empty());

    const std::string empty = R"({"claims":[]})";
    claims = MemoryClaimExtractor::parseResponse(empty, passage, config, error);
    CHECK(error.empty());
    CHECK(claims.empty());

    claims = MemoryClaimExtractor::parseResponse("nao e json", passage, config, error);
    CHECK(claims.empty());
    CHECK(!error.empty());
}

TEST(memory_lenses_facets_rebuild_with_claims_and_distinct_embedding_roles) {
    using taskforge::memory::EmbeddingConfig;
    using taskforge::memory::MemoryFacets;
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;

    EmbeddingConfig embedding;
    embedding.model = "embeddinggemma-2";
    embedding.dim = 768;
    const std::string retrievalFingerprint = taskforge::memory::embeddingFingerprint(embedding);
    const std::string symmetricFingerprint =
        taskforge::memory::embeddingFingerprintForRole(embedding, true);
    CHECK(retrievalFingerprint != symmetricFingerprint);
    CHECK(taskforge::memory::embeddingSymmetricPrefix("embeddinggemma-2") ==
          " task: sentence similarity | query:  ");
    CHECK(taskforge::memory::embeddingSymmetricPrefix("qwen3-embedding-4b").find("similarity") !=
          std::string::npos);

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-lenses-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const fs::path db = root / "memory.db";
    const std::string scope = "project:lenses-test";
    std::string error;

    MemoryStore store(db.string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "lenses-test"));
    const std::string entity = store.resolveNode(scope, "Guia", "entity");
    const std::string valueA = store.resolveNode(scope, "4.5:1", "value");
    const std::string valueB = store.resolveNode(scope, "3:1", "value");
    CHECK(!entity.empty() && !valueA.empty() && !valueB.empty());

    const auto claimA = store.recordEdge(
        scope, entity, valueA, "HAS_VALUE", taskforge::Json::object(),
        "2026-01-01", "", 0.8, "active", "claim", "prop-a",
        taskforge::Json{{"claim", true}, {"lens", "ab"}, {"quote", "contraste 4.5:1"}});
    const auto claimB = store.recordEdge(
        scope, entity, valueB, "HAS_VALUE", taskforge::Json::object(),
        "2026-01-01", "", 0.7, "active", "claim", "prop-b",
        taskforge::Json{{"claim", true}, {"lens", "cd"}, {"quote", "contraste 3:1"}});
    CHECK(!claimA.empty() && !claimB.empty());
    CHECK(store.edgeLensNames(claimA).size() == 1);
    CHECK(store.edgeLensNames(claimB).size() == 1);

    auto report = MemoryFacets::rebuild(store, scope, embedding, true);
    CHECK(report.value("ok", false));
    CHECK(report.value("edgesWithLens", 0LL) >= 2);
    auto facets = store.listFacets(scope, entity);
    CHECK(facets.size() == 2);
    CHECK(!facets[0].supportingClaimsJson.empty());
    CHECK(!facets[0].embeddingFingerprint.empty());
    CHECK(facets[0].embeddingFingerprint != retrievalFingerprint);
    const std::string abLens = store.ensureLens(scope, "ab");
    long long revisionA = 0;
    for (const auto& facet : facets) {
        if (facet.lensId == abLens) revisionA = facet.revision;
    }
    CHECK(revisionA > 0);
    report = MemoryFacets::rebuild(store, scope, embedding, true);
    CHECK(report.value("changed", 0LL) == 0);
    for (const auto& facet : store.listFacets(scope, entity)) {
        if (facet.lensId == abLens) CHECK(facet.revision == revisionA);
    }

    const auto claimC = store.recordEdge(
        scope, entity, valueA, "HAS_VALUE", taskforge::Json{{"value", "4.5:1"}},
        "2026-02-01", "", 0.9, "active", "claim", "prop-c",
        taskforge::Json{{"claim", true}, {"lens", "ab"}, {"quote", "contraste atualizado"}});
    CHECK(!claimC.empty());
    report = MemoryFacets::rebuild(store, scope, embedding, true);
    CHECK(report.value("changed", 0LL) >= 1);
    facets = store.listFacets(scope, entity);
    CHECK(facets.size() == 2);
    bool abFound = false;
    for (const auto& facet : facets) {
        if (facet.lensId == store.ensureLens(scope, "ab")) {
            CHECK(facet.revision > revisionA);
            CHECK(facet.supportingClaimsJson.find(claimC) != std::string::npos);
            abFound = true;
        }
    }
    CHECK(abFound);

    const auto lensIds = store.edgeIdsForLenses(scope, {"ab"});
    CHECK(std::find(lensIds.begin(), lensIds.end(), claimC) != lensIds.end());
    CHECK(std::find(lensIds.begin(), lensIds.end(), claimB) == lensIds.end());

    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_paths_utility_is_beta_with_prior_and_decay) {
    using taskforge::memory::MemoryPaths;
    using taskforge::memory::PathOptions;
    PathOptions options;
    options.prior = 1.0;
    options.mu = 0.0;
    CHECK(std::abs(MemoryPaths::utility(1, 0, 0, 0, options) - 2.0 / 3.0) < 1e-9);
    CHECK(std::abs(MemoryPaths::utility(0, 1, 0, 0, options) - 1.0 / 3.0) < 1e-9);
    CHECK(MemoryPaths::utility(1, 0, 0, 0, options) < 1.0);
    options.mu = 1.0;
    const double decayed = MemoryPaths::utility(1, 0, 0, 10, options);
    CHECK(decayed < MemoryPaths::utility(1, 0, 0, 0, options));
    const double outOfOrder = MemoryPaths::utility(1, 0, 10, 5, options);
    CHECK(std::abs(outOfOrder - MemoryPaths::utility(1, 0, 0, 0, options)) < 1e-9);
}

TEST(memory_paths_consolidate_idempotently_and_suspend_dependencies) {
    using taskforge::memory::MemoryPaths;
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::PathOptions;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-paths-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const fs::path db = root / "memory.db";
    const std::string scope = "project:paths-test";
    std::string error;

    MemoryStore store(db.string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "paths-test"));
    const std::string subject = store.resolveNode(scope, "Guia", "entity");
    const std::string object = store.resolveNode(scope, "4.5:1", "value");
    const std::string claim1 = store.recordEdge(
        scope, subject, object, "HAS_VALUE", taskforge::Json::object(), "2026-01-01", "",
        0.8, "active", "claim", "p1",
        taskforge::Json{{"claim", true}, {"lens", "ab"}, {"quote", "q1"}});
    const std::string claim2 = store.recordEdge(
        scope, subject, object, "HAS_VALUE", taskforge::Json::object(), "2026-02-01", "",
        0.8, "active", "claim", "p2",
        taskforge::Json{{"claim", true}, {"lens", "ab"}, {"quote", "q2"}});
    CHECK(!claim1.empty() && !claim2.empty());

    auto makeTrace = [&](const std::string& id, const std::string& input) {
        MemoryTraceRecord trace;
        trace.traceId = id;
        trace.scopeId = scope;
        trace.taskType = "ab";
        trace.outcome = "success";
        trace.inputHash = input;
        trace.createdAt = "2026-11-01T00:00:00Z";
        trace.used = taskforge::Json::array({claim1, claim2});
        return trace;
    };
    PathOptions options;
    options.minDistinctInputs = 3;
    std::vector<MemoryTraceRecord> traces{makeTrace("trace-1", "input-1")};
    auto report = MemoryPaths::consolidate(store, scope, traces, options);
    CHECK(report.value("ok", false));
    auto paths = store.listPaths(scope);
    CHECK(paths.size() == 1);
    CHECK(paths[0].state == "candidate");
    CHECK(paths[0].uses == 1);
    CHECK(paths[0].distinctInputs == 1);
    const std::string pathId = paths[0].id;

    report = MemoryPaths::consolidate(store, scope, traces, options);
    CHECK(report.value("ok", false));
    paths = store.listPaths(scope);
    CHECK(paths.size() == 1);
    CHECK(paths[0].uses == 1);   // trace_id idempotente
    traces.push_back(makeTrace("trace-2", "input-2"));
    MemoryPaths::consolidate(store, scope, traces, options);
    paths = store.listPaths(scope);
    CHECK(paths[0].uses == 2);
    CHECK(paths[0].distinctInputs == 2);
    CHECK(paths[0].state == "candidate");
    traces.push_back(makeTrace("trace-3", "input-3"));
    MemoryPaths::consolidate(store, scope, traces, options);
    paths = store.listPaths(scope);
    CHECK(paths[0].distinctInputs == 3);
    CHECK(paths[0].state == "active");
    CHECK(paths[0].success == 3);
    CHECK(store.pathSummary(scope).value("active", 0LL) == 1);
    CHECK(store.pathsForClaim(claim1).size() == 1);
    CHECK(store.setPathState(scope, pathId, "retired", "test"));
    CHECK(store.getPath(scope, pathId).value("state", std::string()) == "retired");

    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_paths_retract_suspend_revalidate_and_retire) {
    using taskforge::memory::MemoryEdgeRecord;
    using taskforge::memory::MemoryPaths;
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::PathOptions;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-path-invalidation";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const fs::path db = root / "memory.db";
    std::string error;
    MemoryStore store(db.string());
    CHECK(store.open(error));
    PathOptions options;
    options.minDistinctInputs = 1;

    auto makeTrace = [](const std::string& scope, const std::string& id,
                        const std::string& claim) {
        MemoryTraceRecord trace;
        trace.traceId = id;
        trace.scopeId = scope;
        trace.taskType = "ap";
        trace.outcome = "success";
        trace.inputHash = "same-input";
        trace.createdAt = "2026-11-01T00:00:00Z";
        trace.used = taskforge::Json::array({claim});
        return trace;
    };

    // Retração sem substituto: suspende, sem alterar a afirmação.
    {
        const std::string scope = "project:path-retract";
        CHECK(store.ensureScope(scope, "project", "", "retract"));
        const std::string subject = store.resolveNode(scope, "Guia", "entity");
        const std::string object = store.resolveNode(scope, "valor", "value");
        const std::string claim = store.recordEdge(
            scope, subject, object, "UNIQUE_PREDICATE", taskforge::Json::object(),
            "2026-01-01", "", 0.8, "active", "claim", "retract",
            taskforge::Json{{"claim", true}, {"lens", "ab"}});
        MemoryPaths::consolidate(store, scope, {makeTrace(scope, "trace-r", claim)}, options);
        CHECK(store.listPaths(scope).at(0).state == "active");
        CHECK(store.invalidateEdge(claim, "2026-11-02", "retracted", "test"));
        CHECK(store.listPaths(scope).at(0).state == "suspended");
        MemoryPaths::reconcile(store, scope, "claim_retracted");
        CHECK(store.listPaths(scope).at(0).state == "suspended");
        MemoryEdgeRecord edge;
        CHECK(store.getEdge(scope, claim, edge));
        CHECK(edge.status != "active");
    }

    // Substituição compatível: troca a revisão e mantém o caminho ativo.
    {
        const std::string scope = "project:path-revalidate";
        CHECK(store.ensureScope(scope, "project", "", "revalidate"));
        const std::string subject = store.resolveNode(scope, "Guia", "entity");
        const std::string object = store.resolveNode(scope, "valor", "value");
        const std::string oldClaim = store.recordEdge(
            scope, subject, object, "HAS_VALUE", taskforge::Json::object(),
            "2026-01-01", "", 0.8, "active", "claim", "old",
            taskforge::Json{{"claim", true}, {"lens", "ab"}});
        MemoryPaths::consolidate(store, scope, {makeTrace(scope, "trace-v", oldClaim)}, options);
        CHECK(store.listPaths(scope).at(0).state == "active");
        CHECK(store.invalidateEdge(oldClaim, "2026-11-02", "superseded", "test"));
        const std::string newClaim = store.recordEdge(
            scope, subject, object, "HAS_VALUE", taskforge::Json::object(),
            "2026-11-02", "", 0.9, "active", "claim", "new",
            taskforge::Json{{"claim", true}, {"lens", "ab"}});
        const auto report = MemoryPaths::reconcile(store, scope, "claim_replaced");
        CHECK(report.value("reactivated", 0LL) == 1);
        const auto paths = store.listPaths(scope);
        CHECK(paths.at(0).state == "active");
        CHECK(paths.at(0).revision >= 2);
        CHECK(paths.at(0).claimIds.size() == 1);
        CHECK(paths.at(0).claimIds.at(0) == newClaim);
    }

    // Substituição incompatível: retira o caminho.
    {
        const std::string scope = "project:path-retire";
        CHECK(store.ensureScope(scope, "project", "", "retire"));
        const std::string subject = store.resolveNode(scope, "Guia", "entity");
        const std::string object = store.resolveNode(scope, "valor", "value");
        const std::string oldClaim = store.recordEdge(
            scope, subject, object, "HAS_VALUE", taskforge::Json::object(),
            "2026-01-01", "", 0.8, "active", "claim", "old",
            taskforge::Json{{"claim", true}, {"lens", "ab"}});
        MemoryPaths::consolidate(store, scope, {makeTrace(scope, "trace-x", oldClaim)}, options);
        CHECK(store.listPaths(scope).at(0).state == "active");
        CHECK(store.invalidateEdge(oldClaim, "2026-11-02", "superseded", "test"));
        const std::string other = store.resolveNode(scope, "outra entidade", "entity");
        store.recordEdge(scope, subject, other, "HAS_VALUE", taskforge::Json::object(),
                         "2026-11-02", "", 0.9, "active", "claim", "incompatible",
                         taskforge::Json{{"claim", true}, {"lens", "ab"}});
        const auto report = MemoryPaths::reconcile(store, scope, "claim_replaced");
        CHECK(report.value("retired", 0LL) == 1);
        CHECK(store.listPaths(scope).at(0).state == "retired");
    }

    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_paths_serving_requires_all_claims_eligible) {
    using taskforge::memory::MemoryPaths;
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::PathOptions;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-path-serving";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:path-serving";
    std::string error;
    MemoryStore store((root / "memory.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "serving"));
    const std::string subject = store.resolveNode(scope, "Guia", "entity");
    const std::string object = store.resolveNode(scope, "4.5:1", "value");
    const std::string claim = store.recordEdge(
        scope, subject, object, "HAS_CONTRAST", taskforge::Json::object(),
        "2026-01-01", "", 0.8, "active", "claim", "serving",
        taskforge::Json{{"claim", true}, {"lens", "ab"}, {"access", "local"}});
    MemoryTraceRecord trace;
    trace.traceId = "trace-serving";
    trace.scopeId = scope;
    trace.taskType = "ab";
    trace.outcome = "success";
    trace.inputHash = "input-serving";
    trace.createdAt = "2026-11-01T00:00:00Z";
    trace.used = taskforge::Json::array({claim});
    PathOptions options;
    options.minDistinctInputs = 1;
    MemoryPaths::consolidate(store, scope, {trace}, options);

    auto served = MemoryPaths::serve(store, scope, "ab", "", {}, 2, 0.0);
    CHECK(!served.value("served", false));   // acesso local exige local
    served = MemoryPaths::serve(store, scope, "ab", "", {"local"}, 2, 0.0);
    CHECK(served.value("served", false));
    CHECK(served["paths"][0].value("text", std::string()).find("[MEMO:path:") !=
          std::string::npos);

    CHECK(store.invalidateEdge(claim, "2026-11-02", "retracted", "test"));
    served = MemoryPaths::serve(store, scope, "ab", "", {"local"}, 2, 0.0);
    CHECK(!served.value("served", false));   // uma afirmação inelegível bloqueia tudo

    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_paths_shortcuts_are_derived_and_follow_path_state) {
    using taskforge::memory::MemoryPaths;
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::PathOptions;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-path-shortcuts";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:path-shortcuts";
    std::string error;
    MemoryStore store((root / "memory.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "shortcuts"));
    const std::string src = store.resolveNode(scope, "Guia", "entity");
    const std::string dst = store.resolveNode(scope, "4.5:1", "value");
    const std::string claim = store.recordEdge(
        scope, src, dst, "HAS_CONTRAST", taskforge::Json::object(),
        "2026-01-01", "", 0.8, "active", "claim", "shortcut",
        taskforge::Json{{"claim", true}, {"lens", "ab"}});
    MemoryTraceRecord trace;
    trace.traceId = "trace-shortcut";
    trace.scopeId = scope;
    trace.taskType = "ab";
    trace.outcome = "success";
    trace.inputHash = "input-shortcut";
    trace.createdAt = "2026-11-01T00:00:00Z";
    trace.used = taskforge::Json::array({claim});
    PathOptions options;
    options.minDistinctInputs = 1;
    MemoryPaths::consolidate(store, scope, {trace}, options);
    const std::string pathId = store.listPaths(scope).at(0).id;
    const auto evidenceBefore = store.evidenceSummary(scope);

    const auto report = MemoryPaths::materializeShortcuts(store, scope, 0.5, 1);
    CHECK(report.value("active", 0LL) == 1);
    auto shortcut = store.shortcutForPath(scope, pathId);
    CHECK(shortcut.value("status", std::string()) == "active");
    CHECK(shortcut.value("metadata", std::string()).find("\"derived\":true") !=
          std::string::npos);
    CHECK(store.evidenceSummary(scope).value("snapshots", 0LL) ==
          evidenceBefore.value("snapshots", 0LL));
    for (const auto& edge : store.searchEdges(scope, "Guia", 20)) {
        CHECK(edge.relation != "via_caminho");
    }

    CHECK(store.setPathState(scope, pathId, "suspended", "test"));
    shortcut = store.shortcutForPath(scope, pathId);
    CHECK(shortcut.value("status", std::string()) == "superseded");
    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_service_serves_paths_in_brief_and_search) {
    using taskforge::memory::MemoryBriefInfo;
    using taskforge::memory::MemoryPaths;
    using taskforge::memory::MemoryService;
    using taskforge::memory::MemoryTraceRecord;
    using taskforge::memory::PathOptions;
    using taskforge::memory::PathServingConfig;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-path-service";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    auto& memory = MemoryService::getInstance();
    memory.closeProject("path-service-test");
    CHECK(memory.configure("path-service-test", true, (root / "memory.db").string()));
    auto* store = memory.store("path-service-test");
    CHECK(store != nullptr);
    const std::string scope = "project:path-service-test";
    const std::string subject = store->resolveNode(scope, "Guia", "entity");
    const std::string object = store->resolveNode(scope, "4.5:1", "value");
    const std::string claim = store->recordEdge(
        scope, subject, object, "HAS_CONTRAST", taskforge::Json::object(),
        "2026-01-01", "", 0.8, "active", "claim", "service",
        taskforge::Json{{"claim", true}, {"lens", "ab"}});
    PathOptions pathOptions;
    pathOptions.minDistinctInputs = 3;
    std::vector<MemoryTraceRecord> traces;
    for (int i = 0; i < 3; ++i) {
        MemoryTraceRecord trace;
        trace.traceId = "trace-service-" + std::to_string(i);
        trace.scopeId = scope;
        trace.taskType = "ab";
        trace.outcome = "success";
        trace.inputHash = "input-" + std::to_string(i);
        trace.createdAt = "2026-11-01T00:00:00Z";
        trace.used = taskforge::Json::array({claim});
        traces.push_back(trace);
    }
    MemoryPaths::consolidate(*store, scope, traces, pathOptions);
    const auto paths = store->listPaths(scope);
    CHECK(paths.size() == 1);
    CHECK(paths[0].state == "active");
    PathServingConfig serving;
    serving.enabled = true;
    serving.minUtility = 0.5;
    serving.minUses = 3;
    serving.maxPaths = 1;
    CHECK(memory.configurePathServing("path-service-test", serving));

    MemoryBriefInfo info;
    const std::string brief = memory.buildBrief(
        "path-service-test", "pipeline", {}, {}, 4000, true, false, &info,
        "ab", "intent", "", "");
    CHECK(brief.find("[MEMO:path:") != std::string::npos);
    CHECK(info.pathIds.size() == 1);
    CHECK(info.pathClaimIds.size() == 1);
    CHECK(info.pathClaimIds[0] == claim);

    std::vector<taskforge::memory::MemoryHitRef> hits;
    const std::string search = memory.searchContext(
        "path-service-test", "contraste", 5, {}, &hits, "", "", {}, "ab", "intent");
    CHECK(search.find("[MEMO:path:") != std::string::npos);
    bool pathHit = false;
    bool claimHit = false;
    for (const auto& hit : hits) {
        if (hit.kind == "path") pathHit = true;
        if (hit.id == claim) claimHit = true;
    }
    CHECK(pathHit);
    CHECK(claimHit);
    memory.closeProject("path-service-test");
    fs::remove_all(root, ec);
}

TEST(memory_bridges_propose_hypotheses_without_creating_edges) {
    using taskforge::memory::BridgeOptions;
    using taskforge::memory::MemoryBridges;
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryTraceRecord;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-bridges";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:bridges";
    std::string error;
    MemoryStore store((root / "memory.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "bridges"));
    const std::string subject = store.resolveNode(scope, "Guia", "entity");
    const std::string a = store.resolveNode(scope, "4.5:1", "value");
    const std::string b = store.resolveNode(scope, "3:1", "value");
    const std::string claimA = store.recordEdge(
        scope, subject, a, "HAS_CONTRAST", taskforge::Json::object(),
        "2026-01-01", "", 0.8, "active", "claim", "bridge-a",
        taskforge::Json{{"claim", true}, {"lens", "ab"}});
    const std::string claimB = store.recordEdge(
        scope, subject, b, "HAS_CONTRAST", taskforge::Json::object(),
        "2026-01-02", "", 0.8, "active", "claim", "bridge-b",
        taskforge::Json{{"claim", true}, {"lens", "cd"}});
    CHECK(!claimA.empty() && !claimB.empty());
    MemoryTraceRecord trace;
    trace.traceId = "trace-bridge";
    trace.scopeId = scope;
    trace.taskType = "ab";
    trace.outcome = "success";
    trace.inputHash = "input-bridge";
    trace.createdAt = "2026-11-01T00:00:00Z";
    trace.used = taskforge::Json::array({claimA, claimB});
    const auto evidenceBefore = store.evidenceSummary(scope);
    const size_t edgeBefore = store.listEdges(scope, "active", 10000).size();

    BridgeOptions options;
    options.maxProposals = 1;
    options.maxPerEntity = 1;
    auto report = MemoryBridges::detect(store, scope, {trace}, options);
    CHECK(report.value("ok", false));
    CHECK(report.value("proposed", 0LL) == 1);
    const auto proposals = store.listProposals(scope, "pending", 10);
    CHECK(proposals.size() == 1);
    CHECK(proposals[0].kind == "bridge_hypothesis");
    CHECK(store.listEdges(scope, "active", 10000).size() == edgeBefore);   // hipótese, nunca aresta automática
    CHECK(store.evidenceSummary(scope).value("snapshots", 0LL) ==
          evidenceBefore.value("snapshots", 0LL));

    report = MemoryBridges::detect(store, scope, {trace}, options);
    CHECK(report.value("deduped", 0LL) == 1);
    CHECK(store.listProposals(scope, "pending", 10).size() == 1);
    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_traversal_beam_finds_path_and_respects_budget_and_access) {
    using taskforge::memory::MemoryAnchors;
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryTraversal;
    using taskforge::memory::TraversalOptions;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-traversal";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:traversal";
    std::string error;
    MemoryStore store((root / "memory.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "traversal"));
    const std::string start = store.resolveNode(scope, "Guia", "entity");
    std::vector<std::string> nodes{start};
    for (int i = 1; i <= 12; ++i) {
        nodes.push_back(store.resolveNode(scope, "Passo " + std::to_string(i), "entity"));
    }
    for (size_t i = 0; i + 1 < nodes.size(); ++i) {
        const std::string id = store.recordEdge(
            scope, nodes[i], nodes[i + 1], "NEXT", taskforge::Json::object(),
            "2026-01-01", "", 0.9, "active", "claim", "traversal",
            taskforge::Json{{"claim", true}, {"lens", "ab"}});
        CHECK(!id.empty());
    }
    const std::string localEdge = store.recordEdge(
        scope, nodes[1], nodes[11], "LOCAL_ONLY", taskforge::Json::object(),
        "2026-01-01", "", 0.9, "active", "claim", "traversal",
        taskforge::Json{{"claim", true}, {"lens", "ab"}, {"access", "local"}});
    CHECK(!localEdge.empty());

    const auto anchors = MemoryAnchors::resolve(store, scope, "Guia", 5);
    CHECK(!anchors.empty());
    CHECK(anchors[0].id == start);
    const long long versionBefore = store.knowledgeVersion();
    TraversalOptions options;
    options.beamWidth = 3;
    options.maxDepth = 4;
    options.maxResults = 12;
    options.timeBudgetMs = 1000;
    auto result = MemoryTraversal::run(store, scope, "Guia", "ab", options, {});
    CHECK(result.value("ok", false));
    CHECK(!result.value("abstained", true));
    CHECK(result["nodes"].size() >= 4);
    CHECK(result["coverage"].contains("bestPathUtility"));
    CHECK(result["coverage"].contains("sustainedFraction"));
    CHECK(result["coverage"].contains("conflicts"));
    CHECK(result["coverage"].contains("intentDistance"));
    CHECK(result["coverage"].value("abstained", true) == false);
    CHECK(store.knowledgeVersion() == versionBefore);

    auto local = MemoryTraversal::run(store, scope, "Guia", "ab", options, {"local"});
    bool localSeen = false;
    for (const auto& node : local["nodes"]) {
        if (node.value("id", std::string()) == localEdge) localSeen = true;
    }
    CHECK(localSeen);
    auto publicOnly = MemoryTraversal::run(store, scope, "Guia", "ab", options, {});
    for (const auto& node : publicOnly["nodes"]) {
        CHECK(node.value("id", std::string()) != localEdge);
    }

    TraversalOptions limited;
    limited.expandedLimit = 1;
    limited.beamWidth = 1;
    limited.maxDepth = 4;
    const auto bounded = MemoryTraversal::run(store, scope, "Guia", "ab", limited, {});
    CHECK(bounded["nodes"].size() <= 1);

    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_anchors_resolve_natural_language_query) {
    using taskforge::memory::MemoryAnchors;
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-anchors-query";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::string scope = "project:anchors-query";
    std::string error;
    MemoryStore store((root / "memory.db").string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "anchors-query"));
    const std::string start = store.resolveNode(scope, "Guia", "entity");
    const std::string next = store.resolveNode(scope, "Passo 1", "entity");
    const std::string edge = store.recordEdge(
        scope, start, next, "DERIVA_DE", taskforge::Json::object(),
        "2026-01-01", "", 0.9, "active", "claim", "anchors",
        taskforge::Json{{"claim", true}, {"lens", "origem"}});
    CHECK(!edge.empty());

    const auto anchors = MemoryAnchors::resolve(
        store, scope, "Guia de contraste: rastrear a origem da regra", 5);
    CHECK(!anchors.empty());
    CHECK(anchors[0].id == start);
    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_paths_exploration_fraction_and_thompson_bounds) {
    using taskforge::memory::MemoryPaths;
    size_t explored = 0;
    for (uint64_t seed = 0; seed < 10000; ++seed) {
        if (MemoryPaths::shouldExplore(0.1, seed)) ++explored;
    }
    CHECK(explored >= 900 && explored <= 1100);
    for (uint64_t seed = 0; seed < 100; ++seed) {
        const double sample = MemoryPaths::thompsonSample(3, 2, seed);
        CHECK(sample >= 0.0 && sample <= 1.0);
    }
    CHECK(!MemoryPaths::shouldExplore(0.0, 1));
    CHECK(MemoryPaths::shouldExplore(1.0, 1));
}

TEST(model_router_decides_by_confidence_privacy_and_shadow) {
    using taskforge::rt::ModelRouter;
    using taskforge::rt::ModelTier;
    using taskforge::rt::RoutingConfig;
    using taskforge::rt::RoutingStats;

    RoutingConfig config;
    config.mode = "binary";
    config.localSmall = ModelTier{"local_small", "local", "small", 0.1};
    config.localLarge = ModelTier{"local_large", "local", "large", 0.2};
    config.frontier = ModelTier{"frontier", "deepseek", "deepseek-flash", 1.0};
    config.pMin = 0.5;
    RoutingStats none;
    auto decision = ModelRouter::decide(none, config);
    CHECK(decision.tier == "frontier");
    CHECK(decision.reason == "insufficient_data");

    RoutingStats good;
    good.success = 9;
    good.failure = 1;
    decision = ModelRouter::decide(good, config);
    CHECK(decision.tier == "local_large");
    CHECK(decision.provider == "local");
    CHECK(decision.confidence > 0.8);

    RoutingStats bad;
    bad.success = 1;
    bad.failure = 9;
    decision = ModelRouter::decide(bad, config);
    CHECK(decision.tier == "frontier");

    RoutingConfig privacy = config;
    privacy.localOnly = true;
    decision = ModelRouter::decide(good, privacy);
    CHECK(decision.tier == "local_large");
    CHECK(decision.reason == "privacy_local_only");

    RoutingConfig shadow = config;
    shadow.mode = "shadow";
    ModelTier current{"current", "openai", "gpt-current", 1.0};
    decision = ModelRouter::decide(good, shadow, &current);
    CHECK(decision.shadow);
    CHECK(decision.shadowTier == "local_large");
    CHECK(decision.provider == "openai");
    CHECK(decision.model == "gpt-current");

    RoutingStats cold;
    decision = ModelRouter::decide(cold, shadow, &current);
    CHECK(decision.shadow);
    CHECK(decision.tier == "current");
    CHECK(decision.shadowTier == "frontier");
    CHECK(decision.provider == "openai");
    CHECK(decision.model == "gpt-current");

    auto escalated = ModelRouter::escalate(decision, config, "validator_failed");
    CHECK(escalated.escalated);
    CHECK(escalated.tier == "frontier");
    CHECK(escalated.reason == "validator_failed");

    RoutingConfig off;
    off.mode = "off";
    decision = ModelRouter::decide(good, off, &current);
    CHECK(decision.reason == "routing_off");
    CHECK(decision.provider == "openai");
}

TEST(memory_claim_extractor_uses_injected_studio_local_agent) {
    using taskforge::memory::ClaimExtractorConfig;
    using taskforge::memory::MemoryClaimExtractor;
    ClaimExtractorConfig config;
    config.enabled = true;
    config.maxItems = 2;
    config.agent.id = "memory.claims";
    config.agent.graph = "pipelines/memory-claims.json";
    config.agent.node = "extract";
    bool sawCatalog = false;
    bool sawSchema = false;
    bool sawAgent = false;
    MemoryClaimExtractor::setIntelligence(
        [&](const taskforge::memory::ClaimIntelligenceRequest& request) {
            sawCatalog = request.catalog.find("MENTIONS") != std::string::npos;
            sawSchema = request.schemaJson.find("predicates") != std::string::npos;
            sawAgent = request.agent.id == "memory.claims" &&
                       request.agent.graph == "pipelines/memory-claims.json" &&
                       request.agent.node == "extract";
            taskforge::memory::ClaimIntelligenceResult result;
            result.ok = true;
            result.content = R"({"claims":[{"subject":"Lia","predicate":"MENTIONS","object":"tea","quote":"tea"}]})";
            return result;
        });
    std::string error;
    const auto claims = MemoryClaimExtractor::extract("Lia usa tea.", config, error);
    CHECK(error.empty());
    CHECK(claims.size() == 1);
    CHECK(claims[0].predicate == "MENTIONS");
    CHECK(sawCatalog);
    CHECK(sawSchema);
    CHECK(sawAgent);
    MemoryClaimExtractor::setIntelligence(taskforge::assistant::studioClaimIntelligence());
}

TEST(memory_claim_agent_config_routes_to_registered_studio_agent) {
    using taskforge::Json;
    using taskforge::memory::ClaimAgentRef;
    using taskforge::memory::ClaimExtractorConfig;
    using taskforge::memory::ClaimIntelligenceRequest;
    using taskforge::memory::ClaimIntelligenceResult;
    using taskforge::memory::MemoryClaimExtractor;

    const Json memory = Json::parse(R"JSON({
      "claimExtraction": {
        "enabled": true,
        "agent": {
          "id": "memory.claims",
          "graph": "pipelines/memory-claims.json",
          "node": "extract"
        }
      }
    })JSON");
    const ClaimExtractorConfig config = MemoryClaimExtractor::configFromJson(memory);
    CHECK(config.enabled);
    CHECK(config.agent.id == "memory.claims");
    CHECK(config.agent.graph == "pipelines/memory-claims.json");
    CHECK(config.agent.node == "extract");

    bool routed = false;
    taskforge::assistant::registerStudioClaimAgent(
        "memory.claims", [&](const ClaimIntelligenceRequest& request) {
            routed = request.agent.id == "memory.claims" &&
                     request.agent.graph == "pipelines/memory-claims.json" &&
                     request.agent.node == "extract";
            ClaimIntelligenceResult result;
            result.ok = true;
            result.content = R"({"claims":[]})";
            return result;
        });
    ClaimIntelligenceRequest request;
    request.agent = config.agent;
    const ClaimIntelligenceResult result =
        taskforge::assistant::studioClaimIntelligence()(request);
    CHECK(result.ok);
    CHECK(routed);

    bool graphRouted = false;
    taskforge::assistant::registerStudioClaimAgent(
        "pipelines/memory-claims.json", [&](const ClaimIntelligenceRequest& graphRequest) {
            graphRouted = graphRequest.agent.id.empty() &&
                          graphRequest.agent.graph == "pipelines/memory-claims.json" &&
                          graphRequest.agent.node == "extract";
            ClaimIntelligenceResult graphResult;
            graphResult.ok = true;
            graphResult.content = R"({"claims":[]})";
            return graphResult;
        });
    request.agent = ClaimAgentRef{};
    request.agent.graph = "pipelines/memory-claims.json";
    request.agent.node = "extract";
    const ClaimIntelligenceResult graphResult =
        taskforge::assistant::studioClaimIntelligence()(request);
    CHECK(graphResult.ok);
    CHECK(graphRouted);

    taskforge::assistant::clearStudioClaimAgents();
    request.agent = ClaimAgentRef{};
    request.agent.id = "missing.agent";
    const ClaimIntelligenceResult missing =
        taskforge::assistant::studioClaimIntelligence()(request);
    CHECK(!missing.ok);
    CHECK(missing.error.find("nao registrado") != std::string::npos);
}

TEST(memory_claim_agents_from_graph_are_listed) {
    using taskforge::Json;
    const Json graph = Json::parse(R"JSON({
      "version": "1.0.0",
      "metadata": {
        "graphName": "ClaimUi",
        "projectId": "claim-ui",
        "globalDefaults": {}
      },
      "nodes": [
        {
          "id": "claims",
          "label": "Agente de Claims",
          "type": "agent",
          "position": {"x": 0, "y": 0},
          "inputs": [],
          "outputs": [],
          "agentSettings": {
            "model": {"provider": "local", "model": "local-claims"},
            "memory": {"enabled": false}
          }
        }
      ],
      "edges": []
    })JSON");
    taskforge::assistant::registerStudioClaimAgentsFromGraph(
        graph, "pipelines/main.json");
    const Json agents = taskforge::assistant::studioClaimAgentsJson();
    CHECK(agents.size() == 1);
    CHECK(agents[0].value("id", std::string()) == "claims");
    CHECK(agents[0].value("label", std::string()) == "Agente de Claims");
    CHECK(agents[0].value("graph", std::string()) == "pipelines/main.json");
    CHECK(agents[0].value("node", std::string()) == "claims");
    taskforge::assistant::clearStudioClaimAgents();
    CHECK(taskforge::assistant::studioClaimAgentsJson().size() == 0);
}

TEST(memory_claim_extractor_precision_on_annotated_fifty_passages) {
    using taskforge::memory::ClaimExtractorConfig;
    using taskforge::memory::MemoryClaimExtractor;
    namespace fs = std::filesystem;

    fs::path fixture = fs::current_path() / "tests" / "fixtures" / "memory-claims" / "annotated.json";
    if (!fs::exists(fixture)) {
        fixture = fs::current_path().parent_path() / "tests" / "fixtures" / "memory-claims" / "annotated.json";
    }
    CHECK(fs::exists(fixture));
    if (!fs::exists(fixture)) return;

    std::ifstream in(fixture, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const taskforge::Json suite = taskforge::Json::parse(text);
    CHECK(suite["cases"].size() == 50);
    ClaimExtractorConfig config;
    size_t truePositive = 0;
    size_t falsePositive = 0;
    size_t expectedPositive = 0;
    for (const auto& item : suite["cases"]) {
        const bool expected = item.value("expected", false);
        if (expected) ++expectedPositive;
        std::string error;
        const auto claims = MemoryClaimExtractor::parseResponse(
            item["response"].dump(), item.value("passage", std::string()), config, error);
        const bool predicted = !claims.empty();
        if (predicted && expected) ++truePositive;
        if (predicted && !expected) ++falsePositive;
    }
    CHECK(expectedPositive == 40);
    CHECK(truePositive == 40);
    CHECK(falsePositive == 0);
    const double precision = truePositive + falsePositive == 0
        ? 0.0 : static_cast<double>(truePositive) /
                    static_cast<double>(truePositive + falsePositive);
    CHECK(std::abs(precision - 1.0) < 1e-9);
}

TEST(memory_claims_promote_with_lens_evidence_and_temporal_conflicts) {
    using taskforge::memory::MemoryClaimExtractor;
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-claims-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const fs::path db = root / "memory.db";
    const std::string scope = "project:claims-test";
    std::string error;

    MemoryStore store(db.string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "claims-test"));
    const std::string subject = store.resolveNode(scope, "Guia de contraste", "entity");
    const std::string objectA = store.resolveNode(scope, "4.5:1", "value");
    const std::string objectB = store.resolveNode(scope, "3:1", "value");
    const std::string objectC = store.resolveNode(scope, "2:1", "value");
    CHECK(!subject.empty() && !objectA.empty() && !objectB.empty() && !objectC.empty());

    auto makeClaim = [&](const std::string& from, const std::string& to,
                         const std::string& objectName, const std::string& objectId,
                         const std::string& quote) {
        taskforge::Json payload{{"subject", "Guia de contraste"}, {"subjectId", subject},
                                {"predicate", "HAS_VALUE"}, {"object", objectName},
                                {"objectId", objectId}, {"value", ""}, {"unit", "ratio"},
                                {"polarity", "positive"}, {"qualifiers", taskforge::Json::object()},
                                {"validFrom", from}, {"validTo", to}, {"lens", "ab"},
                                {"quote", quote}, {"knownPredicate", true},
                                {"passageHash", "passage-hash"}, {"passageId", "psg_1"}};
        taskforge::Json evidence = taskforge::Json::array({
            taskforge::Json{{"kind", "passage"}, {"quote", quote}}});
        return store.recordProposal(scope, "claim", payload, "", evidence, 0.8);
    };

    const std::string first = makeClaim("2020-01-01", "2021-01-01", "4.5:1", objectA, "contraste minimo");
    CHECK(!first.empty());
    std::string promotedFirst;
    CHECK(store.promoteProposal(scope, first, "test", error, &promotedFirst));
    CHECK(!promotedFirst.empty());
    taskforge::memory::MemoryEdgeRecord edge;
    CHECK(store.getEdge(scope, promotedFirst, edge));
    const taskforge::Json metadata = taskforge::jsonutil::tryParse(edge.metadata)
        .value_or(taskforge::Json::object());
    CHECK(metadata.value("lens", std::string()) == "ab");
    CHECK(metadata.value("claim", false));
    const auto evidence = store.listEvidence(scope, "claim", promotedFirst, 10);
    CHECK(!evidence.empty());

    const std::string disjoint = makeClaim("2022-01-01", "", "3:1", objectB, "contraste minimo");
    CHECK(!disjoint.empty());
    std::string promotedDisjoint;
    CHECK(store.promoteProposal(scope, disjoint, "test", error, &promotedDisjoint));
    CHECK(store.getEdge(scope, promotedFirst, edge));
    CHECK(edge.status == "active");
    CHECK(store.getEdge(scope, promotedDisjoint, edge));
    CHECK(edge.status == "active");

    const std::string overlapping = makeClaim("2020-06-01", "", "2:1", objectC, "contraste minimo");
    CHECK(!overlapping.empty());
    std::string promotedOverlap;
    CHECK(store.promoteProposal(scope, overlapping, "test", error, &promotedOverlap));
    CHECK(store.getEdge(scope, promotedFirst, edge));
    CHECK(edge.status != "active");
    CHECK(store.getEdge(scope, promotedOverlap, edge));
    CHECK(edge.status == "active");

    CHECK(store.markClaimExtraction(scope, "psg_1", "passage-hash", "fp-1", "proposed"));
    CHECK(store.claimExtractionSeen(scope, "passage-hash", "fp-1"));
    CHECK(!store.claimExtractionSeen(scope, "passage-hash", "fp-2"));
    CHECK(!MemoryClaimExtractor::parseResponse("{}", "passage", {}, error).size());

    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_recurrence_report_counts_verdicts_citations_and_reuse) {
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryUsageRecord;
    using taskforge::memory::MemoryValidationRecord;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-recurrence-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const fs::path db = root / "memory.db";
    const std::string scope = "project:recurrence-test";
    std::string error;

    MemoryStore store(db.string());
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "recurrence-test"));

    const std::string intent = taskforge::project::RunnerSecurity::sha256("template alpha");
    const char* cited[] = {"m1", "m2", "m3", "m1", "m2"};
    for (int i = 0; i < 5; ++i) {
        const std::string run = "run-" + std::to_string(i);
        MemoryEpisodeRecord episode;
        episode.scopeId = scope;
        episode.runId = run;
        episode.nodeId = "alpha-node";
        episode.itemId = "item-" + std::to_string(i);
        episode.kind = "agent_success";
        episode.content = "ok";
        episode.taskType = "alpha";
        episode.outcome = "success";
        episode.inputHash = "input-" + std::to_string(i);  // 5 inputs distintos
        episode.intentTemplateHash = intent;
        const std::string episodeId = store.recordEpisode(episode);
        CHECK(!episodeId.empty());
        const auto loaded = store.getEpisode(scope, episodeId);
        CHECK(loaded.value("intentTemplateHash", std::string()) == intent);

        MemoryValidationRecord validation;
        validation.scopeId = scope;
        validation.runId = run;
        validation.nodeId = "alpha-node";
        validation.episodeId = episodeId;
        validation.validatorId = "artifact-rules";
        validation.validatorVersion = "v1";
        validation.ok = true;
        CHECK(!store.recordValidation(validation).empty());
        CHECK(store.recordHit(scope, run, "alpha-node", cited[i], "lesson", true, true));

        MemoryUsageRecord usage;
        usage.scopeId = scope;
        usage.runId = run;
        usage.nodeId = "alpha-node";
        usage.provider = "mock";
        usage.model = "mock";
        usage.totalTokens = 100 * (i + 1);
        usage.calls = 1;
        usage.outcome = "success";
        CHECK(store.recordUsage(usage));
    }

    const auto report = store.recurrenceReport(scope, "", 0.70, 0.30, 5, 3, 0.20);
    CHECK(report.value("ok", false));
    CHECK(report.value("decision", std::string()) == "continue_full");
    CHECK(report["taskTypes"].size() == 1);
    const auto& task = report["taskTypes"][0];
    CHECK(task.value("taskType", std::string()) == "alpha");
    CHECK(task.value("executions", 0LL) == 5);
    CHECK(task.value("executionsWithVerdict", 0LL) == 5);
    CHECK(std::abs(task.value("approvalRate", 0.0) - 1.0) < 1e-9);
    CHECK(task.value("distinctInputs", 0LL) == 5);
    CHECK(std::abs(task.value("citationRate", 0.0) - 1.0) < 1e-9);
    CHECK(task.value("reusedExecutions", 0LL) == 2);
    CHECK(std::abs(task.value("reuseRate", 0.0) - 0.4) < 1e-9);
    CHECK(std::abs(task.value("tokensPerExecution", 0.0) - 300.0) < 1e-9);
    CHECK(task["intentPairs"].size() == 1);
    CHECK(task["intentPairs"][0].value("intentTemplateHash", std::string()) == intent);
    CHECK(task.value("ok", false));

    // O template muda o hash; o item e o input nao.
    const std::string otherIntent = taskforge::project::RunnerSecurity::sha256("template beta");
    CHECK(otherIntent != intent);
    MemoryEpisodeRecord other;
    other.scopeId = scope;
    other.runId = "run-other";
    other.nodeId = "alpha-node";
    other.itemId = "outro-item";
    other.kind = "agent_success";
    other.content = "ok";
    other.taskType = "alpha";
    other.outcome = "success";
    other.inputHash = "outro-input";
    other.intentTemplateHash = otherIntent;
    const std::string otherId = store.recordEpisode(other);
    CHECK(store.getEpisode(scope, otherId).value("intentTemplateHash", std::string()) == otherIntent);

    store.close();
    fs::remove_all(root, ec);
}

TEST(memory_store_read_only_copy_rejects_writes) {
    using taskforge::memory::MemoryStore;
    namespace fs = std::filesystem;

    const fs::path root = fs::temp_directory_path() / "arestrix-memory-readonly-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const fs::path db = root / "memory.db";
    const std::string scope = "project:readonly-test";
    std::string error;

    {
        MemoryStore source(db.string());
        CHECK(source.open(error));
        CHECK(source.ensureScope(scope, "project", "", "readonly-test"));
        CHECK(!source.recordLesson(scope, "ab", "contraste",
                                   "Mantenha contraste minimo de 4.5:1", "seed").empty());
    }
    CHECK(MemoryStore::sealForReadOnly(db.string(), error));

    MemoryStore ro(db.string(), MemoryStore::kMaxActiveLessons, true);
    CHECK(ro.open(error));
    CHECK(ro.isReadOnly());
    CHECK(ro.getLessons(scope, "ab").size() == 1);
    CHECK(ro.recordLesson(scope, "ab", "sombra", "Nao use sombra no texto", "seed").empty());
    ro.close();

    fs::remove_all(root, ec);
}

TEST(memory_predicate_cardinality_controls_fact_overwrite) {
    using taskforge::memory::MemoryStore;
    using taskforge::memory::isMultiValuedPredicate;
    using taskforge::memory::isSingleValuedPredicate;
    namespace fs = std::filesystem;

    CHECK(isSingleValuedPredicate("PREFERS"));
    CHECK(!isSingleValuedPredicate("default_model"));
    taskforge::memory::MemoryCatalog::instance().setMode("off");
    CHECK(isSingleValuedPredicate("default_model"));
    taskforge::memory::MemoryCatalog::instance().setMode("warn");
    CHECK(isMultiValuedPredicate("USES"));
    CHECK(isMultiValuedPredicate("PRODUCES"));

    const fs::path dir = makeTempDir("memory-predicates");
    MemoryStore store((dir / "memory.db").string());
    std::string error;
    CHECK(store.open(error));
    const std::string scope = "project:predicates";
    CHECK(store.ensureScope(scope, "project", "", "predicates"));

    auto promoteFact = [&](const std::string& subject, const std::string& predicate,
                           const std::string& object,
                           const taskforge::Json& qualifiers = taskforge::Json::object()) {
        const std::string proposal = store.recordProposal(
            scope, "fact",
            taskforge::Json{{"subject", subject}, {"predicate", predicate}, {"object", object},
                            {"qualifiers", qualifiers}},
            "", taskforge::Json::array({taskforge::Json{{"kind", "test"}}}), 0.8);
        std::string promoted;
        std::string promoteError;
        CHECK(!proposal.empty());
        CHECK(store.promoteProposal(scope, proposal, "test", promoteError, &promoted));
        CHECK(promoteError.empty());
        return promoted;
    };

    const std::string dark = promoteFact("editor", "PREFERS", "dark",
                                         taskforge::Json{{"slot", "editor"}});
    const std::string light = promoteFact("editor", "PREFERS", "light",
                                          taskforge::Json{{"slot", "editor"}});
    CHECK(!dark.empty() && !light.empty());
    taskforge::memory::MemoryEdgeRecord darkEdge;
    CHECK(store.getEdge(scope, dark, darkEdge));
    CHECK(darkEdge.status == "superseded");

    size_t preferredActive = 0;
    for (const auto& edge : store.listEdges(scope, "active")) {
        if (edge.relation == "PREFERS") ++preferredActive;
    }
    CHECK(preferredActive == 1);

    promoteFact("editor", "USES", "read");
    promoteFact("editor", "USES", "write");
    size_t usesActive = 0;
    for (const auto& edge : store.listEdges(scope, "active")) {
        if (edge.relation == "USES") ++usesActive;
    }
    CHECK(usesActive == 2);

    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_failure_proposals_normalize_and_dedupe) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;

    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_failure_proposal_" + stamp);
    const std::string pId = "failure-proposal-" + stamp;
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, (root / "knowledge.db").string()));

    const std::string first = memory.proposeLesson(
        pId, "dom", "agent_failure",
        "Falha no agente X: req 550e8400-e29b-41d4-a716-446655440000 em "
        "2026-10-31T12:00:00Z codigo 123456789",
        "agent", "agent_exception");
    const std::string second = memory.proposeLesson(
        pId, "dom", "agent_failure",
        "Falha no agente X: req 11111111-2222-3333-4444-555555555555 em "
        "2025-01-01T00:00:00Z codigo 987654321",
        "agent", "agent_exception");
    CHECK(!first.empty());
    CHECK(first == second);

    auto proposals = memory.listProposals(pId, "pending", 100);
    CHECK(proposals.size() == 1);
    if (!proposals.empty()) {
        const std::string payload = proposals[0].value("payloadJson", std::string());
        CHECK(payload.find("\"errorClass\":\"agent_exception\"") != std::string::npos);
        CHECK(payload.find("550e8400") == std::string::npos);
    }

    const std::string taskFailure = memory.proposeLesson(
        pId, "dom", "agent_failure", "Agente X excedeu o limite de 30 turnos",
        "agent", "task_max_turns");
    CHECK(!taskFailure.empty());
    CHECK(taskFailure != first);
    CHECK(memory.listProposals(pId, "pending", 100).size() == 2);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_failure_classification_uses_enum_not_text) {
    using taskforge::rt::AgentFailure;
    using taskforge::rt::isInfrastructureErrorClass;
    using taskforge::rt::memoryErrorClass;
    using taskforge::rt::normalizeFailureText;
    CHECK(memoryErrorClass("rate_limited", 429) == "provider_429");
    CHECK(memoryErrorClass("", 401) == "auth_401_403_or_missing_key");
    CHECK(memoryErrorClass("", 403) == "auth_401_403_or_missing_key");
    CHECK(memoryErrorClass("api_key_missing", 0) == "auth_401_403_or_missing_key");
    CHECK(memoryErrorClass("gateway_required", 0) == "auth_401_403_or_missing_key");
    CHECK(memoryErrorClass("", 503) == "provider_5xx");
    CHECK(memoryErrorClass("", 500) == "provider_5xx");
    CHECK(memoryErrorClass("budget_exceeded", 402) == "gateway_or_budget_block");
    CHECK(memoryErrorClass("model_not_configured", 0) == "config_model_or_skill_missing");
    CHECK(memoryErrorClass("tools_unsupported", 0) == "config_model_or_skill_missing");
    CHECK(memoryErrorClass("bad_response", 0) == "transport_timeout");
    CHECK(memoryErrorClass("task_max_turns", 0) == "task_max_turns");
    CHECK(memoryErrorClass("task_max_runs", 0) == "task_max_runs");
    CHECK(isInfrastructureErrorClass("provider_429"));
    CHECK(isInfrastructureErrorClass("auth_401_403_or_missing_key"));
    CHECK(isInfrastructureErrorClass("sandbox_or_tool_unavailable"));
    CHECK(!isInfrastructureErrorClass("task_max_turns"));
    CHECK(!isInfrastructureErrorClass("agent_exception"));
    CHECK(!isInfrastructureErrorClass("task_max_runs"));

    AgentFailure failure("provider fora do ar", "provider_503");
    CHECK(failure.errorClass() == "provider_503");
    CHECK(std::string(failure.what()) == "provider fora do ar");

    const std::string first =
        "Falha no agente X: req 550e8400-e29b-41d4-a716-446655440000 em "
        "2026-10-31T12:00:00Z codigo 123456789";
    const std::string second =
        "Falha no agente X: req 11111111-2222-3333-4444-555555555555 em "
        "2025-01-01T00:00:00Z codigo 987654321";
    CHECK(normalizeFailureText(first) == normalizeFailureText(second));
    CHECK(normalizeFailureText(first).find("550e8400") == std::string::npos);
    CHECK(normalizeFailureText(first).find("2026-10-31") == std::string::npos);
    CHECK(normalizeFailureText("  erro   simples  ") == "erro simples");
}

TEST(memory_snapshot_preserves_decay_fields) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-snapshot-decay");
    MemoryStore store((dir / "memory.db").string());
    std::string error;
    CHECK(store.open(error));
    const std::string scope = "project:snapshot-decay";
    CHECK(store.ensureScope(scope, "project", "", "snapshot"));
    const std::string root = store.ensureNode(scope, "node-s-root", "project", "Projeto");
    const std::string leaf = store.ensureNode(scope, "node-s-leaf", "entity", "Folha");
    const std::string edgeId = store.recordEdge(scope, root, leaf, "USES", taskforge::Json(),
                                                "", "", 0.7, "active", "test");
    CHECK(!edgeId.empty());
    CHECK(store.updateEdgeState(scope, edgeId, "active", "", 0.6, taskforge::Json::object(),
                                "", "2020-02-02T00:00:00Z", "2020-01-01T00:00:00Z", error));
    CHECK(store.addAlias(scope, "folha", leaf, "test"));
    const std::string playbookId = store.recordPlaybook(
        scope, "snapshot_task", "Snapshot playbook",
        taskforge::Json::array({taskforge::Json{{"tool", "read"}},
                                taskforge::Json{{"tool", "write"}}}),
        taskforge::Json::object(), 0.7, "active", "ep-snapshot",
        taskforge::Json::array({taskforge::Json{{"kind", "episode"}, {"id", "ep-snapshot"}}}),
        2, 1);
    CHECK(!playbookId.empty());
    auto snapshot = store.toCognitiveJson(scope);
    CHECK(snapshot["edges"].is_array());
    CHECK(snapshot["aliases"].is_array());

    CHECK(store.purge(scope, taskforge::memory::MemoryPurgeOptions{false, false}));
    CHECK(store.importCognitiveJson(scope, snapshot, error));
    taskforge::memory::MemoryEdgeRecord restored;
    CHECK(store.getEdge(scope, edgeId, restored));
    CHECK(restored.dormantAt == "2020-02-02T00:00:00Z");
    CHECK(restored.lastUsed == "2020-01-01T00:00:00Z");
    CHECK(store.nodeByAlias(scope, "folha") == leaf);
    taskforge::memory::MemoryPlaybookRecord restoredPlaybook;
    CHECK(store.getPlaybook(scope, playbookId, restoredPlaybook));
    CHECK(restoredPlaybook.successCount == 2);
    CHECK(restoredPlaybook.failureCount == 1);
    CHECK(restoredPlaybook.status == "active");
    CHECK(restoredPlaybook.stepsJson.find("read") != std::string::npos);
    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_playbook_compiler_and_brief) {
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryService;
    const fs::path dir = makeTempDir("memory-playbook");
    const fs::path db = dir / "memory.db";
    const std::string pId = "memory-playbook-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, db.string()));

    auto makeEpisode = [&](const std::string& id, const std::string& outcome,
                           const std::string& taskType) {
        MemoryEpisodeRecord episode;
        episode.scopeId = "project:" + pId;
        episode.runId = "run-" + id;
        episode.nodeId = "agent-" + id;
        episode.kind = outcome == "success" ? "agent_success" : "agent_failure";
        episode.content = "episode " + id;
        episode.taskType = taskType;
        episode.outcome = outcome;
        episode.toolCalls = taskforge::Json::array({
            taskforge::Json{{"name", "read"}, {"ok", true}},
            taskforge::Json{{"name", "write"}, {"ok", true}}});
        episode.evidence = taskforge::Json::array(
            {taskforge::Json{{"kind", "artifact"}, {"id", id}}});
        return memory.recordEpisode(pId, episode);
    };

    const std::string success1 = makeEpisode("p1", "success", "svg_playbook");
    const std::string success2 = makeEpisode("p2", "success", "svg_playbook");
    const std::string failure1 = makeEpisode("p3", "failure", "svg_playbook");
    const std::string failureOnly = makeEpisode("p4", "failure", "sem_sucesso");
    CHECK(!success1.empty() && !success2.empty() && !failure1.empty() && !failureOnly.empty());

    CHECK(memory.extractProposals(pId, success1) >= 1);
    auto playbooks = memory.listPlaybooks(pId, "svg_playbook", "", 10);
    CHECK(playbooks.size() == 1);
    CHECK(playbooks[0].value("status", std::string()) == "candidate");
    CHECK(playbooks[0].value("successCount", 0LL) == 1);

    CHECK(memory.extractProposals(pId, success2) >= 1);
    playbooks = memory.listPlaybooks(pId, "svg_playbook", "", 10);
    CHECK(playbooks.size() == 1);
    CHECK(playbooks[0].value("status", std::string()) == "candidate");
    CHECK(playbooks[0].value("successCount", 0LL) == 2);
    const double confidenceBefore = playbooks[0].value("confidence", 0.0);

    CHECK(memory.extractProposals(pId, failure1) >= 1);
    playbooks = memory.listPlaybooks(pId, "svg_playbook", "", 10);
    CHECK(playbooks.size() == 1);
    CHECK(playbooks[0].value("failureCount", 0LL) == 1);
    CHECK(playbooks[0].value("confidence", 0.0) < confidenceBefore);

    CHECK(memory.extractProposals(pId, failureOnly) >= 1);
    CHECK(memory.listPlaybooks(pId, "sem_sucesso", "", 10).empty());

    taskforge::memory::MemoryBriefInfo info;
    const std::string brief = memory.buildBrief(pId, "pipeline", {"svg_playbook"}, {},
                                                2000, true, false, &info);
    CHECK(brief.find("ARESTRIX MEMORIA: PLAYBOOKS") == std::string::npos);
    CHECK(brief.find("[PLAYBOOK] svg_playbook") == std::string::npos);
    CHECK(info.playbookIds.empty());

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_workspace_promotion_and_isolation) {
    using taskforge::memory::MemoryService;
    const fs::path dir = makeTempDir("memory-workspace");
    const fs::path projectDb = dir / "projeto" / ".arestrix" / "memory" / "memory.db";
    const fs::path workspaceDb = dir / "projeto" / ".workspace" / "memory" / "memory.db";
    const fs::path siblingDb = dir / "irmao" / ".workspace" / "memory" / "memory.db";
    const std::string pA = "workspace-project-a";
    const std::string pB = "workspace-project-b";
    const std::string wsA = "workspace-a";
    const std::string wsB = "workspace-b";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pA);
    memory.closeProject(pB);
    CHECK(memory.configure(pA, true, projectDb.string()));
    CHECK(memory.configureProjectWorkspace(pA, wsA, workspaceDb.string()));
    CHECK(memory.configure(pB, true, (dir / "irmao" / ".arestrix" / "memory" / "memory.db").string()));
    CHECK(memory.configureProjectWorkspace(pB, wsB, siblingDb.string()));

    const std::string privateLesson = memory.recordLesson(pA, "privado", "manual",
                                                          "REGRA-PRIVADA-PROJETO", "seed");
    CHECK(!privateLesson.empty());
    auto* workspaceA = memory.workspaceStore(wsA);
    CHECK(workspaceA != nullptr);
    CHECK(!workspaceA->recordLesson("workspace:" + wsA, "compartilhado", "manual",
                                    "REGRA-WORKSPACE", "seed").empty());
    auto* workspaceB = memory.workspaceStore(wsB);
    CHECK(workspaceB != nullptr);

    // Projeto le o workspace; workspace nao le o projeto privado.
    auto result = memory.searchContext(pA, "REGRA-WORKSPACE", 10, {});
    CHECK(result.find("REGRA-WORKSPACE") != std::string::npos);
    CHECK(result.find("ARESTRIX WORKSPACE MEMORY") != std::string::npos);
    CHECK(workspaceA->searchContext("workspace:" + wsA, "REGRA-PRIVADA-PROJETO", 10, {}).empty());

    // Promocao exige evidencia.
    std::string error;
    CHECK(!memory.promoteToWorkspace(pA, "lesson", privateLesson,
                                     taskforge::Json::array(), "test", error));
    CHECK(error.find("evidencia") != std::string::npos);

    taskforge::Json evidence = taskforge::Json::array(
        {taskforge::Json{{"kind", "manual"}, {"note", "revisado"}}});
    CHECK(memory.promoteToWorkspace(pA, "lesson", privateLesson, evidence, "test", error));
    CHECK(workspaceA->getLessons("workspace:" + wsA, "privado").size() == 1);
    result = memory.searchContext(pA, "REGRA-PRIVADA-PROJETO", 10, {});
    CHECK(result.find("REGRA-PRIVADA-PROJETO") != std::string::npos);

    // Promocao de fato.
    auto* projectStore = memory.store(pA);
    const std::string scopeA = "project:" + pA;
    const std::string rootNode = projectStore->ensureNode(scopeA, "node-w-root", "project", "Projeto");
    const std::string leafNode = projectStore->ensureNode(scopeA, "node-w-leaf", "entity", "Folha");
    CHECK(!rootNode.empty() && !leafNode.empty());
    const std::string factId = projectStore->recordEdge(
        scopeA, rootNode, leafNode, "USES", taskforge::Json(), "", "", 0.8, "active", "test");
    CHECK(!factId.empty());
    CHECK(memory.promoteToWorkspace(pA, "fact", factId, evidence, "test", error));
    bool foundFact = false;
    for (const auto& edge : workspaceA->listEdges("workspace:" + wsA, "active", 100)) {
        if (edge.relation == "USES") foundFact = true;
    }
    CHECK(foundFact);

    // Irmão não enxerga o promovido.
    CHECK(workspaceB->searchContext("workspace:" + wsB, "REGRA-PRIVADA-PROJETO", 10, {}).empty());
    CHECK(memory.workspaceStatus(pA).value("configured", false));
    CHECK(memory.workspaceStatus(pA).value("lessons", 0LL) >= 2);

    memory.closeProject(pA);
    memory.closeProject(pB);
    memory.closeWorkspace(wsA);
    memory.closeWorkspace(wsB);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_institution_status_reads_workspace_parent) {
    using taskforge::memory::MemoryService;
    const fs::path dir = makeTempDir("memory-institution-status");
    const fs::path projectDb = dir / "projeto" / ".arestrix" / "memory" / "memory.db";
    const fs::path workspaceDb = dir / "projeto" / ".workspace" / "memory" / "memory.db";
    const std::string projectId = "institution-project";
    const std::string workspaceId = "institution-workspace";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, projectDb.string()));
    CHECK(memory.configureWorkspace(workspaceId, workspaceDb.string(),
                                    "institution:acme", "acme"));
    CHECK(memory.configureProjectWorkspace(projectId, workspaceId,
                                           workspaceDb.string()));
    auto* store = memory.workspaceStore(workspaceId);
    CHECK(store != nullptr);
    CHECK(!store->recordLesson("institution:acme", "compartilhado", "manual",
                               "REGRA-INSTITUCIONAL", "seed").empty());

    const auto status = memory.institutionStatus(projectId);
    CHECK(status.value("configured", false));
    CHECK(status.value("institutionId", std::string()) == "acme");
    CHECK(status.value("scope", std::string()) == "institution:acme");
    CHECK(status.value("lessons", 0LL) >= 1);

    memory.closeProject(projectId);
    memory.closeWorkspace(workspaceId);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_institution_auth_policy_and_isolation) {
    using taskforge::memory::MemoryInstitutionService;
    using taskforge::memory::MemoryRole;
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-institution");
    const fs::path db = dir / "institution.db";
    MemoryInstitutionService service;
    std::string error;
    CHECK(service.configure("acme", db.string(), error));
    CHECK(service.addToken("viewer-token", "ana", MemoryRole::Viewer));
    CHECK(service.addToken("editor-token", "bruno", MemoryRole::Editor));
    CHECK(service.addToken("admin-token", "carla", "admin"));

    CHECK(service.writeLesson("viewer-token", "geral", "manual", "REGRA-INSTITUCIONAL", error).empty());
    CHECK(error.find("permissao") != std::string::npos);
    const std::string lessonId = service.writeLesson("editor-token", "geral", "manual",
                                                     "REGRA-INSTITUCIONAL", error);
    CHECK(!lessonId.empty());
    const std::string found = service.readContext("viewer-token", "REGRA-INSTITUCIONAL", 10, {}, error);
    CHECK(found.find("REGRA-INSTITUCIONAL") != std::string::npos);
    CHECK(service.readContext("token-invalido", "REGRA-INSTITUCIONAL", 10, {}, error).empty());
    CHECK(error.find("autenticado") != std::string::npos);
    auto status = service.status("admin-token", error);
    CHECK(status.value("ok", false));
    CHECK(status.value("role", std::string()) == "admin");
    CHECK(status.value("lessons", 0LL) >= 1);

    CHECK(service.setPolicy("admin-token", "retention_days", taskforge::Json(30), true, error));
    CHECK(!service.setPolicy("editor-token", "retention_days", taskforge::Json(10), false, error));
    CHECK(error.find("permissao") != std::string::npos);

    // Invariante de escopo: filho nao sobrescreve politica imutavel do ancestral.
    const fs::path policyDb = dir / "policy.db";
    MemoryStore store(policyDb.string());
    CHECK(store.open(error));
    CHECK(store.ensureScope("institution:acme", "institution", "", "acme"));
    CHECK(store.ensureScope("workspace:child", "workspace", "institution:acme", "child"));
    CHECK(store.setPolicy("institution:acme", "retention_days", taskforge::Json(30), true,
                          "admin", error));
    CHECK(!store.setPolicy("workspace:child", "retention_days", taskforge::Json(10), false,
                           "child", error));
    CHECK(error.find("imutavel") != std::string::npos);
    CHECK(store.setPolicy("workspace:child", "allow_external_models", taskforge::Json(false),
                          false, "child", error));
    auto effective = store.effectivePolicy("workspace:child", "retention_days");
    CHECK(effective.value("scopeId", std::string()) == "institution:acme");
    CHECK(effective["value"].get<int>() == 30);
    store.close();

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_institution_http_contract_roles_and_health) {
    using taskforge::memory::handleInstitutionRest;
    using taskforge::memory::MemoryInstitutionService;
    const fs::path dir = makeTempDir("memory-institution-http");
    const fs::path db = dir / "institution.db";
    MemoryInstitutionService service;
    std::string error;
    CHECK(service.configure("acme", db.string(), error));
    CHECK(service.addToken("viewer-token", "ana", "viewer"));
    CHECK(service.addToken("editor-token", "bruno", "editor"));
    CHECK(service.addToken("admin-token", "carla", "admin"));

    auto health = handleInstitutionRest(service, "GET", "/health", "", "");
    CHECK(health.status == 200);
    auto healthJson = taskforge::jsonutil::parse(health.body);
    CHECK(healthJson.value("service", std::string()) == "arestrix-memory");
    CHECK(healthJson.value("authRequired", false));

    auto unauthorized = handleInstitutionRest(service, "GET", "/v1/status", "", "");
    CHECK(unauthorized.status == 401);
    CHECK(unauthorized.body.find("autenticado") != std::string::npos);

    auto viewerStatus = handleInstitutionRest(service, "GET", "/v1/status", "viewer-token", "");
    CHECK(viewerStatus.status == 200);
    auto viewerJson = taskforge::jsonutil::parse(viewerStatus.body);
    CHECK(viewerJson.value("role", std::string()) == "viewer");
    CHECK(viewerJson.value("institutionId", std::string()) == "acme");

    auto viewerWrite = handleInstitutionRest(
        service, "POST", "/v1/lessons", "viewer-token",
        R"({"domain":"geral","triggerError":"manual","lessonRule":"REGRA-HTTP"})");
    CHECK(viewerWrite.status == 403);

    auto editorWrite = handleInstitutionRest(
        service, "POST", "/v1/lessons", "editor-token",
        R"({"domain":"geral","triggerError":"manual","lessonRule":"REGRA-HTTP"})");
    CHECK(editorWrite.status == 200);
    auto editorJson = taskforge::jsonutil::parse(editorWrite.body);
    CHECK(editorJson.value("ok", false));
    CHECK(!editorJson.value("id", std::string()).empty());

    auto context = handleInstitutionRest(
        service, "POST", "/v1/context", "viewer-token",
        R"({"query":"REGRA-HTTP","limit":5})");
    CHECK(context.status == 200);
    CHECK(context.body.find("REGRA-HTTP") != std::string::npos);

    auto editorPolicy = handleInstitutionRest(
        service, "POST", "/v1/policies", "editor-token",
        R"({"key":"retention_days","value":30,"immutable":true})");
    CHECK(editorPolicy.status == 403);

    auto adminPolicy = handleInstitutionRest(
        service, "POST", "/v1/policies", "admin-token",
        R"({"key":"retention_days","value":30,"immutable":true})");
    CHECK(adminPolicy.status == 200);

    auto badBody = handleInstitutionRest(service, "POST", "/v1/lessons", "editor-token", "{}");
    CHECK(badBody.status == 400);

    auto badLimit = handleInstitutionRest(
        service, "POST", "/v1/context", "viewer-token",
        R"({"query":"REGRA-HTTP","limit":"dez"})");
    CHECK(badLimit.status == 400);

    auto missingRoute = handleInstitutionRest(service, "GET", "/v1/nope", "viewer-token", "");
    CHECK(missingRoute.status == 404);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_institution_mcp_tools_and_auth) {
    using taskforge::memory::handleInstitutionMcp;
    using taskforge::memory::MemoryInstitutionService;
    const fs::path dir = makeTempDir("memory-institution-mcp");
    const fs::path db = dir / "institution.db";
    MemoryInstitutionService service;
    std::string error;
    CHECK(service.configure("acme", db.string(), error));
    CHECK(service.addToken("viewer-token", "ana", "viewer"));
    CHECK(service.addToken("editor-token", "bruno", "editor"));

    auto unauthorizedInit = handleInstitutionMcp(
        service, "", taskforge::Json{{"jsonrpc", "2.0"}, {"id", 0}, {"method", "initialize"}});
    CHECK(unauthorizedInit.hasResponse);
    CHECK(unauthorizedInit.httpStatus == 401);

    auto initialize = handleInstitutionMcp(
        service, "viewer-token",
        taskforge::Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"}});
    CHECK(initialize.hasResponse);
    CHECK(initialize.response["result"]["serverInfo"]["name"].str() == "arestrix-memory");

    auto tools = handleInstitutionMcp(
        service, "viewer-token",
        taskforge::Json{{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"}});
    CHECK(tools.hasResponse);
    const std::string toolsDump = tools.response["result"]["tools"].dump();
    CHECK(toolsDump.find("memory_institution_context") != std::string::npos);
    CHECK(toolsDump.find("memory_institution_write_lesson") != std::string::npos);
    CHECK(toolsDump.find("memory_institution_set_policy") != std::string::npos);

    auto viewerWrite = handleInstitutionMcp(
        service, "viewer-token",
        taskforge::Json{{"jsonrpc", "2.0"},
                        {"id", 3},
                        {"method", "tools/call"},
                        {"params", taskforge::Json{{"name", "memory_institution_write_lesson"},
                                                   {"arguments", taskforge::Json{{"domain", "geral"},
                                                                                 {"triggerError", "manual"},
                                                                                 {"lessonRule", "REGRA-MCP"}}}}}});
    CHECK(viewerWrite.hasResponse);
    CHECK(viewerWrite.response["result"]["isError"].get<bool>());

    auto editorWrite = handleInstitutionMcp(
        service, "editor-token",
        taskforge::Json{{"jsonrpc", "2.0"},
                        {"id", 4},
                        {"method", "tools/call"},
                        {"params", taskforge::Json{{"name", "memory_institution_write_lesson"},
                                                   {"arguments", taskforge::Json{{"domain", "geral"},
                                                                                 {"triggerError", "manual"},
                                                                                 {"lessonRule", "REGRA-MCP"}}}}}});
    CHECK(editorWrite.hasResponse);
    CHECK(!editorWrite.response["result"]["isError"].get<bool>());

    auto context = handleInstitutionMcp(
        service, "viewer-token",
        taskforge::Json{{"jsonrpc", "2.0"},
                        {"id", 5},
                        {"method", "tools/call"},
                        {"params", taskforge::Json{{"name", "memory_institution_context"},
                                                   {"arguments", taskforge::Json{{"query", "REGRA-MCP"}}}}}});
    CHECK(context.hasResponse);
    CHECK(!context.response["result"]["isError"].get<bool>());
    CHECK(context.response["result"]["content"][0]["text"].str().find("REGRA-MCP") != std::string::npos);

    auto unauthorized = handleInstitutionMcp(
        service, "bad-token",
        taskforge::Json{{"jsonrpc", "2.0"},
                        {"id", 6},
                        {"method", "tools/call"},
                        {"params", taskforge::Json{{"name", "memory_institution_status"},
                                                   {"arguments", taskforge::Json::object()}}}});
    CHECK(unauthorized.hasResponse);
    CHECK(unauthorized.httpStatus == 401);
    CHECK(unauthorized.response["error"]["code"].get<int>() == -32001);

    auto notification = handleInstitutionMcp(
        service, "viewer-token",
        taskforge::Json{{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}});
    CHECK(!notification.hasResponse);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_institution_token_loader) {
    using taskforge::memory::loadInstitutionTokens;
    using taskforge::memory::MemoryInstitutionService;
    const fs::path dir = makeTempDir("memory-institution-tokens");
    const fs::path db = dir / "institution.db";
    const fs::path tokens = dir / "tokens.txt";
    std::ofstream(tokens) << "# token principal role\n"
                          << "file-token ana viewer\n"
                          << "editor-token bruno editor\n";
    MemoryInstitutionService service;
    std::string error;
    CHECK(service.configure("acme", db.string(), error));
    CHECK(loadInstitutionTokens(service, tokens.string(), "", error));

    taskforge::memory::MemoryPrincipal principal;
    CHECK(service.authenticate("file-token", principal));
    CHECK(principal.id == "ana");
    CHECK(principal.role == taskforge::memory::MemoryRole::Viewer);
    CHECK(service.authenticate("editor-token", principal));
    CHECK(principal.role == taskforge::memory::MemoryRole::Editor);
    CHECK(!service.authenticate("missing", principal));

    MemoryInstitutionService jsonService;
    CHECK(jsonService.configure("acme", (dir / "json.db").string(), error));
    CHECK(loadInstitutionTokens(
        jsonService, "",
        R"([{"token":"admin-token","principal":"carla","role":"admin"}])", error));
    CHECK(jsonService.authenticate("admin-token", principal));
    CHECK(principal.role == taskforge::memory::MemoryRole::Admin);

    CHECK(!loadInstitutionTokens(jsonService, "", R"({"token":"x"})", error));
    CHECK(error.find("array") != std::string::npos);

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_service_brief_respects_budget) {
    using taskforge::memory::MemoryService;
    const fs::path dir = makeTempDir("memory-brief");
    const fs::path db = dir / "memory.db";
    auto& memory = MemoryService::getInstance();
    CHECK(memory.configure("brief-test", true, db.string()));
    CHECK(memory.setWorking("brief-test", "pipeline", "resumo", taskforge::Json(std::string(4000, 'x'))));
    CHECK(!memory.recordLesson("brief-test", "memoria", "teste", "uma regra longa para o teste de orcamento").empty());
    taskforge::memory::MemoryBriefInfo info;
    std::string brief = memory.buildBrief("brief-test", "pipeline", {"memoria"}, {"resumo"}, 10, true, true, &info);
    CHECK(!brief.empty());
    CHECK(brief.find("truncado pelo orcamento") != std::string::npos);
    CHECK(brief.size() < 200);
    CHECK(info.truncated);
    CHECK(info.lessonIds.empty());   // nao registra item que nao entrou no prompt
    taskforge::memory::MemoryBriefInfo fullInfo;
    std::string fullBrief = memory.buildBrief("brief-test", "pipeline", {"memoria"}, {"resumo"}, 2000, true, true, &fullInfo);
    CHECK(fullBrief.find("\"resumo\"") != std::string::npos);
    CHECK(fullInfo.lessonIds.size() == 1);
    CHECK(fullBrief.find("[MEMO:" + fullInfo.lessonIds[0] + "]") != std::string::npos);
    CHECK(fullInfo.workingKeys.size() == 1);
    CHECK(!fullInfo.truncated);
    taskforge::memory::MemoryBriefInfo zeroInfo;
    std::string zeroBrief = memory.buildBrief("brief-test", "pipeline", {"memoria"}, {"resumo"}, 0, true, true, &zeroInfo);
    CHECK(zeroBrief.empty());
    CHECK(zeroInfo.chars == 0 && zeroInfo.estimatedTokens == 0 && !zeroInfo.truncated);
    CHECK(zeroInfo.lessonIds.empty() && zeroInfo.workingKeys.empty());
    memory.closeProject("brief-test");
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_v4_fixture_doctor_reports_planted_violations) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-v4-doctor");
    const fs::path knowledgePath = dir / "knowledge.db";
    const fs::path telemetryPath = dir / "telemetry.db";
    loadFixtureDb(dir, knowledgePath, telemetryPath);
    MemoryStore knowledge(knowledgePath.string());
    MemoryStore telemetry(telemetryPath.string());
    std::string error;
    CHECK(knowledge.open(error));
    CHECK(telemetry.open(error));
    const std::string scope = "project:memory-v4";
    const auto report = knowledge.diagnostics(scope);
    const auto checks = report.value("checks", taskforge::Json::array());
    CHECK(checks.size() == 6);
    auto find = [&](const std::string& id) {
        for (const auto& check : checks) {
            if (check.value("id", std::string()) == id) return check;
        }
        return taskforge::Json::object();
    };
    // D11: MENTIONS e PART_OF sao multi; PREFERS sem slot nao e posicao funcional.
    CHECK(find("functional_overlap").value("violations", 0LL) == 0);
    // A migracao 5 resolve a duplicata do seed antes de criar o indice unico.
    CHECK(find("duplicate_active_edge_hash").value("violations", 0LL) == 0);
    CHECK(find("unknown_predicate_fraction").value("violations", 0LL) >= 1);
    CHECK(find("closure_reasons")["details"].value("closures", 0LL) >= 2);
    CHECK(find("unresolved_derived_inputs").value("violations", 0LL) >= 1);
    CHECK(knowledge.getMeta("schema_version") == "9");
    CHECK(knowledge.purgeCoverageMissing().empty());
    {
        sqlite3* raw = nullptr;
        CHECK(sqlite3_open(knowledgePath.string().c_str(), &raw) == SQLITE_OK);
        sqlite3_stmt* count = nullptr;
        CHECK(sqlite3_prepare_v2(raw,
            "SELECT COUNT(*) FROM memory_audit WHERE action='dedupe_edge_hash'",
            -1, &count, nullptr) == SQLITE_OK);
        CHECK(sqlite3_step(count) == SQLITE_ROW);
        CHECK(sqlite3_column_int(count, 0) == 1);
        sqlite3_finalize(count);
        sqlite3_close(raw);
    }
    const auto telemetryReport = telemetry.diagnostics(scope);
    const auto telemetryChecks = telemetryReport.value("checks", taskforge::Json::array());
    CHECK(telemetryChecks.size() == 6);
    CHECK(telemetryChecks[5].value("violations", 0LL) >= 1);
    knowledge.close();
    telemetry.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_write_txn_rolls_back_invalidate_and_insert) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-writetxn-rollback");
    const std::string path = (dir / "memory.db").string();
    MemoryStore store(path);
    std::string error;
    CHECK(store.open(error));
    const std::string scope = "project:writetxn";
    CHECK(store.ensureScope(scope, "project", "", "writetxn"));
    CHECK(!store.ensureNode(scope, "a", "entity", "a").empty());
    CHECK(!store.ensureNode(scope, "b", "entity", "b").empty());
    CHECK(!store.ensureNode(scope, "c", "entity", "c").empty());
    const std::string oldId = store.recordEdge(scope, "a", "b", "PREFERS", taskforge::Json(),
                                               "", "", 0.8, "active", "test");
    CHECK(!oldId.empty());
    {
        MemoryStore::WriteTxn txn(store, error);
        CHECK(txn.ok());
        CHECK(store.invalidateEdge(oldId, "2026-02-01T00:00:00Z", "test"));
        const std::string newId = store.recordEdge(scope, "a", "c", "PREFERS", taskforge::Json(),
                                                   "2026-02-01T00:00:00Z", "", 0.8, "active", "test");
        CHECK(!newId.empty());
        txn.rollback();
    }
    taskforge::memory::MemoryEdgeRecord oldEdge;
    CHECK(store.getEdge(scope, oldId, oldEdge));
    CHECK(oldEdge.status == "active");
    const auto active = store.listEdges(scope, "active");
    CHECK(std::none_of(active.begin(), active.end(),
                       [](const taskforge::memory::MemoryEdgeRecord& e) {
                           return e.dstId == "c" && e.relation == "PREFERS";
                       }));
    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_write_txn_serializes_functional_promotions) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-writetxn-promote");
    const std::string path = (dir / "memory.db").string();
    const std::string scope = "project:writetxn-promote";
    std::string error;
    std::string p1;
    std::string p2;
    {
        MemoryStore setup(path);
        CHECK(setup.open(error));
        CHECK(setup.ensureScope(scope, "project", "", "writetxn-promote"));
        CHECK(!setup.ensureNode(scope, "e_lia", "entity", "Lia").empty());
        CHECK(!setup.ensureNode(scope, "e_sugar", "entity", "sugar").empty());
        CHECK(!setup.ensureNode(scope, "e_honey", "entity", "honey").empty());
        const auto evidence = taskforge::Json::array({taskforge::Json{{"kind", "test"}}});
        p1 = setup.recordProposal(scope, "claim",
            taskforge::Json{{"subject", "Lia"}, {"subjectId", "e_lia"},
                            {"predicate", "PREFERS"}, {"object", "sugar"},
                            {"objectId", "e_sugar"}, {"validFrom", "2026-01-01T00:00:00Z"},
                            {"qualifiers", taskforge::Json{{"slot", "drink"}}}},
            "", evidence, 0.8);
        p2 = setup.recordProposal(scope, "claim",
            taskforge::Json{{"subject", "Lia"}, {"subjectId", "e_lia"},
                            {"predicate", "PREFERS"}, {"object", "honey"},
                            {"objectId", "e_honey"}, {"validFrom", "2026-01-01T00:00:00Z"},
                            {"qualifiers", taskforge::Json{{"slot", "drink"}}}},
            "", evidence, 0.8);
        CHECK(!p1.empty());
        CHECK(!p2.empty());
        setup.close();
    }
    MemoryStore a(path);
    MemoryStore b(path);
    CHECK(a.open(error));
    CHECK(b.open(error));
    a.setTestInterleaveHook([&](const std::string& step) {
        if (step == "promoteProposal:before_write") {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }
    });
    std::string errorA;
    std::string errorB;
    bool okA = false;
    bool okB = false;
    std::thread ta([&]() { okA = a.promoteProposal(scope, p1, "test", errorA); });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    std::thread tb([&]() { okB = b.promoteProposal(scope, p2, "test", errorB); });
    ta.join();
    tb.join();
    CHECK(okA || okB);
    const auto active = a.listEdges(scope, "active");
    size_t prefers = 0;
    for (const auto& edge : active) {
        if (edge.relation == "PREFERS") ++prefers;
    }
    CHECK(prefers == 1);
    const auto report = a.diagnostics(scope);
    CHECK(report.value("ok", false));
    a.close();
    b.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_two_connections_same_edge_return_same_id) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-writetxn-same-edge");
    const std::string path = (dir / "memory.db").string();
    const std::string scope = "project:same-edge";
    std::string error;
    {
        MemoryStore setup(path);
        CHECK(setup.open(error));
        CHECK(setup.ensureScope(scope, "project", "", "same-edge"));
        CHECK(!setup.ensureNode(scope, "x", "entity", "x").empty());
        CHECK(!setup.ensureNode(scope, "y", "entity", "y").empty());
        setup.close();
    }
    MemoryStore a(path);
    MemoryStore b(path);
    CHECK(a.open(error));
    CHECK(b.open(error));
    std::string idA;
    std::string idB;
    std::atomic<bool> aStarted{false};
    a.setTestInterleaveHook([&](const std::string& step) {
        if (step == "recordEdge:before_insert") {
            aStarted = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    std::thread ta([&]() {
        idA = a.recordEdge(scope, "x", "y", "MENTIONS", taskforge::Json(),
                           "2026-01-01T00:00:00Z", "", 0.8, "active", "test");
    });
    while (!aStarted) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    std::thread tb([&]() {
        idB = b.recordEdge(scope, "x", "y", "MENTIONS", taskforge::Json(),
                           "2026-01-01T00:00:00Z", "", 0.8, "active", "test");
    });
    ta.join();
    tb.join();
    CHECK(!idA.empty());
    CHECK(idA == idB);
    const auto active = a.listEdges(scope, "active");
    CHECK(std::count_if(active.begin(), active.end(),
                        [](const taskforge::memory::MemoryEdgeRecord& e) {
                            return e.relation == "MENTIONS";
                        }) == 1);
    a.close();
    b.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_promote_same_proposal_only_once) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-writetxn-same-proposal");
    const std::string path = (dir / "memory.db").string();
    const std::string scope = "project:same-proposal";
    std::string error;
    std::string proposalId;
    {
        MemoryStore setup(path);
        CHECK(setup.open(error));
        CHECK(setup.ensureScope(scope, "project", "", "same-proposal"));
        CHECK(!setup.ensureNode(scope, "e_lia", "entity", "Lia").empty());
        CHECK(!setup.ensureNode(scope, "e_tea", "entity", "tea").empty());
        proposalId = setup.recordProposal(scope, "claim",
            taskforge::Json{{"subject", "Lia"}, {"subjectId", "e_lia"},
                            {"predicate", "MENTIONS"}, {"object", "tea"},
                            {"objectId", "e_tea"}},
            "", taskforge::Json::array({taskforge::Json{{"kind", "test"}}}), 0.8);
        CHECK(!proposalId.empty());
        setup.close();
    }
    MemoryStore a(path);
    MemoryStore b(path);
    CHECK(a.open(error));
    CHECK(b.open(error));
    std::string errorA;
    std::string errorB;
    bool okA = false;
    bool okB = false;
    std::thread ta([&]() { okA = a.promoteProposal(scope, proposalId, "test", errorA); });
    std::thread tb([&]() { okB = b.promoteProposal(scope, proposalId, "test", errorB); });
    ta.join();
    tb.join();
    CHECK(okA != okB);
    CHECK((errorA.find("pendente") != std::string::npos ||
           errorB.find("pendente") != std::string::npos));
    a.close();
    b.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_operation_key_is_idempotent) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-operation-key");
    const std::string path = (dir / "memory.db").string();
    MemoryStore store(path);
    std::string error;
    CHECK(store.open(error));
    const std::string scope = "project:operation";
    CHECK(store.ensureScope(scope, "project", "", "operation"));
    const auto payload = taskforge::Json{{"domain", "teste"}, {"rule", "regra"}};
    const auto evidence = taskforge::Json::array({taskforge::Json{{"kind", "test"}}});
    const std::string first = store.recordProposal(scope, "lesson", payload, "", evidence, 0.6, "op-1");
    const std::string repeated = store.recordProposal(scope, "lesson", payload, "", evidence, 0.6, "op-1");
    CHECK(!first.empty());
    CHECK(first == repeated);
    const std::string conflict = store.recordProposal(scope, "lesson",
        taskforge::Json{{"domain", "teste"}, {"rule", "outra"}}, "", evidence, 0.6, "op-1");
    CHECK(conflict.empty());
    CHECK(store.lastError().find("chave de operacao") != std::string::npos);
    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_purge_rolls_back_on_failure) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-purge-rollback");
    const std::string path = (dir / "memory.db").string();
    const std::string scope = "project:purge-rollback";
    std::string error;
    {
        MemoryStore setup(path);
        CHECK(setup.open(error));
        CHECK(setup.ensureScope(scope, "project", "", "purge-rollback"));
        CHECK(!setup.ensureNode(scope, "a", "entity", "a").empty());
        CHECK(!setup.ensureNode(scope, "b", "entity", "b").empty());
        CHECK(!setup.recordEdge(scope, "a", "b", "MENTIONS", taskforge::Json(),
                                "", "", 0.8, "active", "test").empty());
        setup.close();
    }
    sqlite3* raw = nullptr;
    CHECK(sqlite3_open(path.c_str(), &raw) == SQLITE_OK);
    CHECK(sqlite3_exec(raw,
        "CREATE TRIGGER fail_purge BEFORE DELETE ON memory_edge "
        "BEGIN SELECT RAISE(ABORT,'purge failure'); END;", nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(raw);
    MemoryStore store(path);
    CHECK(store.open(error));
    CHECK(!store.purge(scope, taskforge::memory::MemoryPurgeOptions{false, false}));
    const auto active = store.listEdges(scope, "active");
    CHECK(active.size() == 1);
    CHECK(store.purgeCoverageMissing().empty());
    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_purge_with_vacuum_runs_after_commit) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-purge-vacuum");
    const std::string path = (dir / "memory.db").string();
    const std::string scope = "project:purge-vacuum";
    MemoryStore store(path);
    std::string error;
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "purge-vacuum"));
    CHECK(!store.ensureNode(scope, "a", "entity", "a").empty());
    CHECK(!store.ensureNode(scope, "b", "entity", "b").empty());
    CHECK(!store.recordEdge(scope, "a", "b", "MENTIONS", taskforge::Json(),
                            "", "", 0.8, "active", "test").empty());
    CHECK(store.purge(scope, taskforge::memory::MemoryPurgeOptions{false, true}));
    CHECK(store.listEdges(scope, "active").empty());
    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_ingest_source_rolls_back_partial_failure) {
    using taskforge::memory::MemoryStore;
    const fs::path dir = makeTempDir("memory-ingest-rollback");
    const std::string path = (dir / "memory.db").string();
    const std::string scope = "project:ingest-rollback";
    MemoryStore store(path);
    std::string error;
    CHECK(store.open(error));
    CHECK(store.ensureScope(scope, "project", "", "ingest-rollback"));
    taskforge::memory::MemorySourceRecord source;
    source.scopeId = scope;
    source.uri = "file://fixture.md";
    source.contentHash = "hash1";
    source.kind = "text";
    source.size = 10;
    taskforge::memory::MemoryPassageRecord p1;
    p1.id = "p1";
    p1.sourceId = "";
    p1.scopeId = scope;
    p1.ordinal = 0;
    p1.text = "um";
    p1.textHash = "h1";
    taskforge::memory::MemoryPassageRecord p2 = p1;
    p2.id = "p2";
    p2.text = "dois";
    p2.textHash = "h2";
    size_t inserted = 0;
    const std::string id = store.ingestSource(source, {p1, p2}, &inserted, error);
    CHECK(id.empty());
    CHECK(inserted == 0);
    const auto summary = store.sourceSummary(scope);
    CHECK(summary.value("sources", 0LL) == 0);
    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_catalog_fingerprint_alias_context_and_override) {
    using taskforge::memory::MemoryCatalog;
    MemoryCatalog catalog;
    catalog.resetBuiltin();
    const std::string baseFingerprint = catalog.fingerprint();
    CHECK(catalog.isKnown("MENTIONS"));
    CHECK(catalog.isMulti("MENTIONS"));
    CHECK(catalog.isFunctional("PREFERS"));
    CHECK(catalog.isStructural("HAS_LESSON"));
    CHECK(!catalog.isClaimable("CONTRADICTS"));
    CHECK(catalog.canonicalName("RUNS_ON") == "LOCATED_IN");
    std::string contextKey;
    std::string contextError;
    CHECK(catalog.canonicalContext("LOCATED_IN",
        taskforge::Json{{"context", "drafting"}}, contextKey, contextError));
    CHECK(contextKey == "{\"context\":\"draft\"}");
    CHECK(catalog.canonicalContext("PREFERS",
        taskforge::Json{{"slot", "beverage"}}, contextKey, contextError));
    CHECK(contextKey == "{\"slot\":\"drink\"}");

    taskforge::Json project = taskforge::Json::parse(R"JSON({
      "overrides": [{"name":"HAS_VALUE","cardinality":"multi","reason":"teste"}],
      "predicates": [{"name":"HAS_VALUE","claimable":true,"cardinality":"multi"}]
    })JSON");
    std::string audit;
    std::string error;
    CHECK(catalog.mergeJson(project, false, &audit, &error));
    CHECK(catalog.find("HAS_VALUE")->cardinality == "multi");
    CHECK(audit.find("HAS_VALUE") != std::string::npos);
    CHECK(catalog.fingerprint() != baseFingerprint);

    MemoryCatalog rejected;
    rejected.resetBuiltin();
    taskforge::Json bad = taskforge::Json::parse(R"JSON({
      "predicates": [{"name":"HAS_VALUE","claimable":true,"cardinality":"multi"}]
    })JSON");
    CHECK(!rejected.mergeJson(bad, false, nullptr, &error));
    CHECK(error.find("override") != std::string::npos);
    MemoryCatalog::instance().resetBuiltin();
    MemoryCatalog::instance().setMode("warn");
}

TEST(memory_catalog_claim_key_normalization) {
    using taskforge::memory::MemoryCatalog;
    MemoryCatalog catalog;
    catalog.resetBuiltin();
    std::string a;
    std::string b;
    std::string error;
    CHECK(catalog.canonicalClaimKey("project:x", "s", "MENTIONS", "", "C++", "C++",
                                    "", "{}", "positive", a, error));
    CHECK(catalog.canonicalClaimKey("project:x", "s", "MENTIONS", "", "C", "C",
                                    "", "{}", "positive", b, error));
    CHECK(a != b);
    CHECK(catalog.canonicalClaimKey("project:x", "s", "MENTIONS", "", "mint  tea",
                                    "mint  tea", "", "{}", "positive", a, error));
    CHECK(catalog.canonicalClaimKey("project:x", "s", "MENTIONS", "", "mint tea",
                                    "mint tea", "", "{}", "positive", b, error));
    CHECK(a == b);
    CHECK(catalog.canonicalClaimKey("project:x", "s", "MEASURES", "", "1500 ms",
                                    "1500 ms", "", "{}", "positive", a, error));
    CHECK(catalog.canonicalClaimKey("project:x", "s", "MEASURES", "", "1.5 s",
                                    "1.5 s", "", "{}", "positive", b, error));
    CHECK(a == b);
    CHECK(catalog.canonicalClaimKey("project:x", "s", "MENTIONS", "", "x", "x",
                                    "", "{\"b\":1,\"a\":2}", "positive", a, error));
    CHECK(catalog.canonicalClaimKey("project:x", "s", "MENTIONS", "", "x", "x",
                                    "", "{\"a\":2,\"b\":1}", "positive", b, error));
    CHECK(a == b);
    CHECK(catalog.canonicalClaimKey("project:x", "s", "MENTIONS", "e2", "",
                                    "", "", "{}", "positive", a, error));
    CHECK(catalog.canonicalClaimKey("project:x", "s", "MENTIONS", "", "e2",
                                    "e2", "", "{}", "positive", b, error));
    CHECK(a != b);
}

TEST(memory_promotion_context_aliases_and_multi_cardinality) {
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryCatalog;
    MemoryCatalog::instance().resetBuiltin();
    MemoryCatalog::instance().setMode("warn");
    const fs::path dir = makeTempDir("memory-catalog-promotion");
    MemoryStore store((dir / "memory.db").string());
    std::string error;
    CHECK(store.open(error));
    const std::string scope = "project:catalog-promotion";
    CHECK(store.ensureScope(scope, "project", "", "catalog-promotion"));
    CHECK(!store.ensureNode(scope, "e_lia", "entity", "Lia").empty());
    CHECK(!store.ensureNode(scope, "e_model_a", "entity", "model-a").empty());
    CHECK(!store.ensureNode(scope, "e_model_b", "entity", "model-b").empty());
    auto promote = [&](const std::string& predicate, const std::string& objectId,
                       const taskforge::Json& qualifiers) {
        const std::string proposal = store.recordProposal(
            scope, "claim",
            taskforge::Json{{"subject", "Lia"}, {"subjectId", "e_lia"},
                            {"predicate", predicate}, {"object", objectId},
                            {"objectId", objectId}, {"qualifiers", qualifiers}},
            "", taskforge::Json::array({taskforge::Json{{"kind", "test"}}}), 0.8);
        std::string promoted;
        std::string promoteError;
        CHECK(store.promoteProposal(scope, proposal, "test", promoteError, &promoted));
        CHECK(promoteError.empty());
        return promoted;
    };
    const std::string first = promote("RUNS_ON", "e_model_a",
                                      taskforge::Json{{"context", "drafting"}});
    const std::string second = promote("USES_MODEL", "e_model_b",
                                       taskforge::Json{{"context", "draft"}});
    CHECK(!first.empty() && !second.empty());
    taskforge::memory::MemoryEdgeRecord firstEdge;
    CHECK(store.getEdge(scope, first, firstEdge));
    CHECK(firstEdge.status == "superseded");
    size_t located = 0;
    for (const auto& edge : store.listEdges(scope, "active")) {
        if (edge.relation == "LOCATED_IN") ++located;
    }
    CHECK(located == 1);

    // MENTIONS e multi: duas ocorrencias nao se encerram.
    const std::string mentionsA = promote("MENTIONS", "e_model_a", taskforge::Json::object());
    const std::string mentionsB = promote("MENTIONS", "e_model_b", taskforge::Json::object());
    CHECK(!mentionsA.empty() && !mentionsB.empty());
    size_t mentions = 0;
    for (const auto& edge : store.listEdges(scope, "active")) {
        if (edge.relation == "MENTIONS") ++mentions;
    }
    CHECK(mentions == 2);
    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_prefers_requires_slot_context) {
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryCatalog;
    MemoryCatalog::instance().resetBuiltin();
    MemoryCatalog::instance().setMode("warn");
    const fs::path dir = makeTempDir("memory-catalog-prefers");
    MemoryStore store((dir / "memory.db").string());
    std::string error;
    CHECK(store.open(error));
    const std::string scope = "project:catalog-prefers";
    CHECK(store.ensureScope(scope, "project", "", "catalog-prefers"));
    CHECK(!store.ensureNode(scope, "e_lia", "entity", "Lia").empty());
    CHECK(!store.ensureNode(scope, "e_tea", "entity", "tea").empty());
    CHECK(!store.ensureNode(scope, "e_coffee", "entity", "coffee").empty());
    auto promote = [&](const taskforge::Json& qualifiers, const std::string& objectId) {
        const std::string proposal = store.recordProposal(
            scope, "claim",
            taskforge::Json{{"subject", "Lia"}, {"subjectId", "e_lia"},
                            {"predicate", "PREFERS"}, {"object", objectId},
                            {"objectId", objectId}, {"qualifiers", qualifiers}},
            "", taskforge::Json::array({taskforge::Json{{"kind", "test"}}}), 0.8);
        std::string promoted;
        std::string promoteError;
        CHECK(store.promoteProposal(scope, proposal, "test", promoteError, &promoted));
        return promoted;
    };
    const std::string noSlotA = promote(taskforge::Json::object(), "e_tea");
    const std::string noSlotB = promote(taskforge::Json::object(), "e_coffee");
    CHECK(!noSlotA.empty() && !noSlotB.empty());
    taskforge::memory::MemoryEdgeRecord noSlotEdge;
    CHECK(store.getEdge(scope, noSlotA, noSlotEdge));
    CHECK(noSlotEdge.status == "active");
    CHECK(noSlotEdge.metadata.find("missing_context") != std::string::npos);
    const std::string drinkA = promote(taskforge::Json{{"slot", "beverage"}}, "e_tea");
    const std::string drinkB = promote(taskforge::Json{{"slot", "drink"}}, "e_coffee");
    CHECK(!drinkA.empty() && !drinkB.empty());
    taskforge::memory::MemoryEdgeRecord drinkEdge;
    CHECK(store.getEdge(scope, drinkA, drinkEdge));
    CHECK(drinkEdge.status == "superseded");
    const std::string food = promote(taskforge::Json{{"slot", "food"}}, "e_tea");
    CHECK(!food.empty());
    size_t activePrefers = 0;
    for (const auto& edge : store.listEdges(scope, "active")) {
        if (edge.relation == "PREFERS") ++activePrefers;
    }
    CHECK(activePrefers == 4); // dois sem slot + food + drinkB; drinkA foi encerrado
    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_unknown_and_structural_predicates_modes) {
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryCatalog;
    MemoryCatalog::instance().resetBuiltin();
    MemoryCatalog::instance().setMode("warn");
    const fs::path dir = makeTempDir("memory-catalog-unknown");
    MemoryStore store((dir / "memory.db").string());
    std::string error;
    CHECK(store.open(error));
    const std::string scope = "project:catalog-unknown";
    CHECK(store.ensureScope(scope, "project", "", "catalog-unknown"));
    CHECK(!store.ensureNode(scope, "e_lia", "entity", "Lia").empty());
    CHECK(!store.ensureNode(scope, "e_tea", "entity", "tea").empty());
    auto propose = [&](const std::string& predicate) {
        return store.recordProposal(
            scope, "claim",
            taskforge::Json{{"subject", "Lia"}, {"subjectId", "e_lia"},
                            {"predicate", predicate}, {"object", "tea"},
                            {"objectId", "e_tea"}},
            "", taskforge::Json::array({taskforge::Json{{"kind", "test"}}}), 0.8);
    };
    std::string promoted;
    std::string promoteError;
    const std::string warnProposal = propose("INVENTED_RELATION");
    CHECK(store.promoteProposal(scope, warnProposal, "test", promoteError, &promoted));
    taskforge::memory::MemoryEdgeRecord warnEdge;
    CHECK(store.getEdge(scope, promoted, warnEdge));
    CHECK(warnEdge.metadata.find("\"catalogStatus\":\"unknown\"") != std::string::npos);

    MemoryCatalog::instance().setMode("strict");
    const std::string strictProposal = propose("OTHER_INVENTED");
    CHECK(!store.promoteProposal(scope, strictProposal, "test", promoteError, &promoted));
    CHECK(promoteError == "unknown_predicate");
    CHECK(store.listProposals(scope, "unresolved", 10).size() == 1);

    const std::string structuralProposal = propose("CONTRADICTS");
    CHECK(!store.promoteProposal(scope, structuralProposal, "test", promoteError, &promoted));
    CHECK(promoteError == "structural_predicate");
    MemoryCatalog::instance().setMode("warn");
    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_claim_extractor_validates_catalog_and_structural) {
    using taskforge::memory::ClaimExtractorConfig;
    using taskforge::memory::MemoryClaimExtractor;
    using taskforge::memory::MemoryCatalog;
    MemoryCatalog::instance().resetBuiltin();
    ClaimExtractorConfig config;
    config.enabled = true;
    config.catalogMode = "strict";
    const std::string response = R"JSON({
      "claims": [
        {"subject":"Lia","predicate":"MENTIONS","object":"tea","quote":"tea"},
        {"subject":"Lia","predicate":"CONTRADICTS","object":"tea","quote":"tea"},
        {"subject":"Lia","predicate":"INVENTED_RELATION","object":"tea","quote":"tea"}
      ]
    })JSON";
    std::string error;
    taskforge::Json diagnostics;
    const auto claims = MemoryClaimExtractor::parseResponse(response, "Lia usa tea.",
                                                            config, error, &diagnostics);
    CHECK(claims.size() == 1);
    CHECK(claims[0].predicate == "MENTIONS");
    CHECK(diagnostics.value("rejected", 0LL) >= 2);
    bool sawStructural = false;
    bool sawUnknown = false;
    for (const auto& reason : diagnostics["reasons"]) {
        if (reason.is_string() && reason.str() == "structural_predicate") sawStructural = true;
        if (reason.is_string() && reason.str() == "unknown_predicate") sawUnknown = true;
    }
    CHECK(sawStructural);
    CHECK(sawUnknown);
    MemoryCatalog::instance().resetBuiltin();
}

TEST(memory_support_counts_distinct_source_roots) {
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryCatalog;
    MemoryCatalog::instance().resetBuiltin();
    const fs::path dir = makeTempDir("memory-support-roots");
    MemoryStore store((dir / "memory.db").string());
    std::string error;
    CHECK(store.open(error));
    const std::string scope = "project:support-roots";
    CHECK(store.ensureScope(scope, "project", "", "support-roots"));
    CHECK(!store.ensureNode(scope, "s", "entity", "s").empty());
    CHECK(!store.ensureNode(scope, "o", "entity", "o").empty());
    const std::string a = store.recordEdge(
        scope, "s", "o", "MENTIONS", taskforge::Json(),
        "2026-01-01T00:00:00Z", "", 0.8, "active", "claim", "",
        taskforge::Json{{"sourceUri", "file://page.md"}, {"sourceHash", "v1"}});
    CHECK(!a.empty());
    const std::string b = store.recordEdge(
        scope, "s", "o", "MENTIONS", taskforge::Json(),
        "2026-01-01T00:00:00Z", "", 0.8, "active", "claim", "",
        taskforge::Json{{"sourceUri", "file://other.md"}, {"sourceHash", "v2"}});
    CHECK(a == b);
    taskforge::memory::MemoryEdgeRecord edge;
    CHECK(store.getEdge(scope, a, edge));
    auto metadata = taskforge::jsonutil::tryParse(edge.metadata);
    CHECK(metadata && metadata->value("supportRootCount", 0LL) == 2);
    const std::string claimKey = metadata ? metadata->value("claimKey", std::string()) : "";
    CHECK(!claimKey.empty());
    CHECK(store.claimSupportRootCount(scope, claimKey) == 2);
    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_fixture_backfill_and_multi_closures) {
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryCatalog;
    MemoryCatalog::instance().resetBuiltin();
    MemoryCatalog::instance().setMode("warn");
    const fs::path dir = makeTempDir("memory-catalog-backfill");
    const fs::path knowledgePath = dir / "knowledge.db";
    const fs::path telemetryPath = dir / "telemetry.db";
    loadFixtureDb(dir, knowledgePath, telemetryPath);
    MemoryStore store(knowledgePath.string());
    std::string error;
    CHECK(store.open(error));
    const std::string scope = "project:memory-v4";
    taskforge::memory::MemoryEdgeRecord claim;
    CHECK(store.getEdge(scope, "e_f86_claim", claim));
    CHECK(claim.metadata.find("claimKey") != std::string::npos);
    const auto closures = store.listMultiClosures(scope);
    CHECK(closures.size() >= 2);
    std::string reopenError;
    CHECK(store.reopenEdge(scope, "e_mentions_old", "catalogo multi", reopenError));
    CHECK(reopenError.empty());
    taskforge::memory::MemoryEdgeRecord reopened;
    CHECK(store.getEdge(scope, "e_mentions_old", reopened));
    CHECK(reopened.status == "active");
    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_context_compaction_switch_off_keeps_messages_byte_identical) {
    using taskforge::rt::ChatMessage;
    using taskforge::rt::CompactionConfig;
    using taskforge::rt::ContextCompactor;

    std::vector<ChatMessage> messages;
    ChatMessage task;
    task.role = "user";
    task.text = std::string(400, 't');
    messages.push_back(task);
    for (int i = 0; i < 6; ++i) {
        ChatMessage m;
        m.role = "assistant";
        m.text = std::string(400, static_cast<char>('a' + i));
        messages.push_back(m);
    }
    CompactionConfig config;
    config.enabled = false;
    ContextCompactor compactor(config, [](const std::string&) {
        return std::vector<taskforge::rt::DurableMemoryItem>{
            {"lsn_off", "lesson", "regra que nao deve ser usada"}};
    });
    const auto result = compactor.compact(messages);
    CHECK(!result.applied);
    CHECK(result.fallbackReason == "switch_off");
    CHECK(result.messages.size() == messages.size());
    for (size_t i = 0; i < messages.size(); ++i) {
        CHECK(result.messages[i].toJson().dump() == messages[i].toJson().dump());
    }
}

TEST(memory_context_compaction_preserves_task_and_recent_messages) {
    using taskforge::rt::ChatMessage;
    using taskforge::rt::CompactionConfig;
    using taskforge::rt::ContextCompactor;

    std::vector<ChatMessage> messages;
    ChatMessage task;
    task.role = "user";
    task.text = "TAREFA ATUAL";
    messages.push_back(task);
    for (int i = 0; i < 8; ++i) {
        ChatMessage m;
        m.role = "assistant";
        m.text = "nota antiga " + std::to_string(i) + " " + std::string(300, 'x');
        messages.push_back(m);
    }
    CompactionConfig config;
    config.enabled = true;
    config.keepRecentMessages = 3;
    config.minHistoryChars = 100;
    config.maxSummaryChars = 1200;
    config.maxSummaryTokens = 300;
    ContextCompactor compactor(config, [](const std::string&) {
        return std::vector<taskforge::rt::DurableMemoryItem>{
            {"lsn_task", "lesson", "regra duravel do projeto"}};
    });
    const auto result = compactor.compact(messages);
    CHECK(result.applied);
    CHECK(result.messages.size() == 5);   // task + bloco + 3 recentes
    CHECK(result.messages.front().text == "TAREFA ATUAL");
    CHECK(result.messages[1].text.find("DERIVED SUMMARY") != std::string::npos);
    CHECK(result.messages[2].text == messages[6].text);
    CHECK(result.messages[3].text == messages[7].text);
    CHECK(result.messages[4].text == messages[8].text);
    CHECK(result.compactedTurns == 5);
}

TEST(memory_context_compaction_preserves_system_prefix) {
    using taskforge::rt::ChatMessage;
    using taskforge::rt::CompactionConfig;
    using taskforge::rt::ContextCompactor;

    std::vector<ChatMessage> messages;
    ChatMessage system;
    system.role = "system";
    system.text = "SYSTEM PREFIX";
    messages.push_back(system);
    ChatMessage task;
    task.role = "user";
    task.text = "TAREFA";
    messages.push_back(task);
    for (int i = 0; i < 6; ++i) {
        ChatMessage m;
        m.role = "assistant";
        m.text = std::string(500, 's');
        messages.push_back(m);
    }
    CompactionConfig config;
    config.enabled = true;
    config.keepRecentMessages = 2;
    config.minHistoryChars = 100;
    config.maxSummaryChars = 900;
    config.maxSummaryTokens = 225;
    ContextCompactor compactor(config, [](const std::string&) {
        return std::vector<taskforge::rt::DurableMemoryItem>{
            {"lsn_system", "lesson", "regra do projeto"}};
    });
    const auto result = compactor.compact(messages);
    CHECK(result.applied);
    CHECK(result.messages.size() == 5);   // system + task + bloco + 2 recentes
    CHECK(result.messages[0].role == "system");
    CHECK(result.messages[0].text == "SYSTEM PREFIX");
    CHECK(result.messages[1].text == "TAREFA");
    CHECK(result.messages[2].text.find("DERIVED SUMMARY") != std::string::npos);
    CHECK(result.messages[3].text == messages[6].text);
    CHECK(result.messages[4].text == messages[7].text);
}

TEST(memory_context_compaction_falls_back_without_memory) {
    using taskforge::rt::ChatMessage;
    using taskforge::rt::CompactionConfig;
    using taskforge::rt::ContextCompactor;

    std::vector<ChatMessage> messages;
    ChatMessage task;
    task.role = "user";
    task.text = "tarefa";
    messages.push_back(task);
    for (int i = 0; i < 6; ++i) {
        ChatMessage m;
        m.role = "assistant";
        m.text = std::string(500, 'y');
        messages.push_back(m);
    }
    CompactionConfig config;
    config.enabled = true;
    config.keepRecentMessages = 2;
    config.minHistoryChars = 100;
    ContextCompactor compactor(config, [](const std::string&) {
        return std::vector<taskforge::rt::DurableMemoryItem>{};
    });
    const auto result = compactor.compact(messages);
    CHECK(!result.applied);
    CHECK(result.fallbackReason == "insufficient_memory");
    CHECK(result.messages.size() == messages.size());
}

TEST(memory_context_compaction_provider_failure_keeps_original) {
    using taskforge::rt::ChatMessage;
    using taskforge::rt::CompactionConfig;
    using taskforge::rt::ContextCompactor;

    std::vector<ChatMessage> messages;
    ChatMessage task;
    task.role = "user";
    task.text = "tarefa";
    messages.push_back(task);
    for (int i = 0; i < 6; ++i) {
        ChatMessage m;
        m.role = "assistant";
        m.text = std::string(500, 'z');
        messages.push_back(m);
    }
    CompactionConfig config;
    config.enabled = true;
    config.keepRecentMessages = 2;
    config.minHistoryChars = 100;
    ContextCompactor compactor(config, [](const std::string&) -> std::vector<taskforge::rt::DurableMemoryItem> {
        throw std::runtime_error("store indisponivel");
    });
    const auto result = compactor.compact(messages);
    CHECK(!result.applied);
    CHECK(result.fallbackReason.rfind("provider_error", 0) == 0);
    CHECK(result.messages.size() == messages.size());
}

TEST(memory_context_compaction_preserves_memo_ids_and_budget) {
    using taskforge::rt::ChatMessage;
    using taskforge::rt::CompactionConfig;
    using taskforge::rt::ContextCompactor;

    std::vector<ChatMessage> messages;
    ChatMessage task;
    task.role = "user";
    task.text = "tarefa";
    messages.push_back(task);
    for (int i = 0; i < 6; ++i) {
        ChatMessage m;
        m.role = "assistant";
        m.text = std::string(500, 'q');
        messages.push_back(m);
    }
    CompactionConfig config;
    config.enabled = true;
    config.keepRecentMessages = 2;
    config.minHistoryChars = 100;
    config.maxSummaryChars = 700;
    config.maxSummaryTokens = 175;
    ContextCompactor compactor(config, [](const std::string&) {
        return std::vector<taskforge::rt::DurableMemoryItem>{
            {"lsn_memo", "lesson", "regra citavel"},
            {"psg_memo", "passage", "trecho citavel"}};
    });
    const auto result = compactor.compact(messages);
    CHECK(result.applied);
    CHECK(result.messages[1].text.find("[MEMO:lsn_memo]") != std::string::npos);
    CHECK(result.messages[1].text.find("[MEMO:psg_memo]") != std::string::npos);
    CHECK(result.messages[1].text.size() <= 700);
    CHECK(result.messages[1].text.size() <= 175 * 4);
    CHECK(result.memoryIds.size() == 2);
    CHECK(result.originalChars > result.compactedChars);
    CHECK(result.compactedChars == result.messages[1].text.size());
}

TEST(memory_context_compaction_never_splits_tool_call_pair) {
    using taskforge::rt::ChatMessage;
    using taskforge::rt::CompactionConfig;
    using taskforge::rt::ContextCompactor;
    using taskforge::rt::ChatToolCall;

    auto toolCall = [](const std::string& id) {
        ChatToolCall call;
        call.id = id;
        call.name = "write";
        call.args = taskforge::Json{{"path", "artefatos/" + id + ".txt"}};
        return call;
    };
    std::vector<ChatMessage> messages;
    ChatMessage task;
    task.role = "user";
    task.text = "tarefa";
    messages.push_back(task);
    for (int i = 0; i < 2; ++i) {
        ChatMessage assistant;
        assistant.role = "assistant";
        assistant.text = "passo " + std::to_string(i);
        assistant.toolCalls.push_back(toolCall("c" + std::to_string(i)));
        messages.push_back(assistant);
        ChatMessage result;
        result.role = "tool";
        result.toolCallId = "c" + std::to_string(i);
        result.text = std::string(400, 'r');
        messages.push_back(result);
    }
    CompactionConfig config;
    config.enabled = true;
    config.keepRecentMessages = 2;
    config.minHistoryChars = 100;
    config.maxSummaryChars = 800;
    config.maxSummaryTokens = 200;
    ContextCompactor compactor(config, [](const std::string&) {
        return std::vector<taskforge::rt::DurableMemoryItem>{
            {"lsn_pair", "lesson", "regra de pareamento"}};
    });
    const auto result = compactor.compact(messages);
    CHECK(result.applied);
    CHECK(result.messages.front().text == "tarefa");
    for (size_t i = 0; i < result.messages.size(); ++i) {
        if (result.messages[i].role != "tool") continue;
        CHECK(i > 0);
        CHECK(result.messages[i - 1].role == "assistant");
        CHECK(!result.messages[i - 1].toolCalls.empty());
    }
}

TEST(memory_context_compaction_does_not_change_knowledge_or_path_state) {
    using taskforge::memory::MemoryService;
    using taskforge::rt::ChatMessage;
    using taskforge::rt::CompactionConfig;
    using taskforge::rt::ContextCompactor;

    const fs::path dir = makeTempDir("context-compaction-invariants");
    const std::string projectId = "compaction-invariants";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(projectId);
    CHECK(memory.configure(projectId, true, (dir / "memory.db").string()));
    CHECK(!memory.recordLesson(projectId, "long", "trigger", "O codigo e ORION-42").empty());
    auto* store = memory.store(projectId);
    CHECK(store != nullptr);
    const std::string scope = "project:" + projectId;
    CHECK(!store->ensureNode(scope, "compaction-a", "entity", "Alpha").empty());
    CHECK(!store->ensureNode(scope, "compaction-b", "entity", "Beta").empty());
    const std::string edgeId = store->recordEdge(scope, "compaction-a", "compaction-b",
                                                 "relacao", taskforge::Json(), "", "", 0.8,
                                                 "active", "claim", "test");
    CHECK(!edgeId.empty());
    const std::string pathId = store->upsertPath(scope, "long", "sig", {edgeId}, "intent", "{}");
    CHECK(!pathId.empty());

    const long long versionBefore = memory.knowledgeVersion(projectId);
    auto edgeStatus = [&]() {
        taskforge::memory::MemoryEdgeRecord edge;
        return store->getEdge(scope, edgeId, edge) ? edge.status : std::string();
    };
    const std::string edgeStatusBefore = edgeStatus();
    const std::string pathStateBefore = memory.getPath(projectId, pathId).value("state", std::string());

    std::vector<ChatMessage> messages;
    ChatMessage task;
    task.role = "user";
    task.text = "tarefa longa";
    messages.push_back(task);
    for (int i = 0; i < 6; ++i) {
        ChatMessage m;
        m.role = "assistant";
        m.text = "ORION-42 " + std::string(500, 'k');
        messages.push_back(m);
    }
    CompactionConfig config;
    config.enabled = true;
    config.keepRecentMessages = 2;
    config.minHistoryChars = 100;
    config.maxSummaryChars = 1200;
    config.maxSummaryTokens = 300;
    ContextCompactor compactor(config, [&](const std::string& query) {
        return taskforge::rt::memoryDurableItems(memory, projectId, {"long"}, "long", query);
    });
    const auto result = compactor.compact(messages);
    CHECK(result.applied);
    CHECK(!result.memoryIds.empty());
    CHECK(memory.knowledgeVersion(projectId) == versionBefore);
    CHECK(edgeStatus() == edgeStatusBefore);
    CHECK(memory.getPath(projectId, pathId).value("state", std::string()) == pathStateBefore);

    memory.closeProject(projectId);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_brief_filters_domains_in_sql_and_invalidates_cache) {
    using taskforge::memory::MemoryService;
    namespace fs = std::filesystem;
    const auto stamp = std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    fs::path root = fs::temp_directory_path() / ("arx_test_brief_cache_" + stamp);
    const std::string pId = "brief-cache-" + stamp;
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, (root / "memory.db").string()));
    CHECK(!memory.recordLesson(pId, "design", "t", "regra de design").empty());
    CHECK(!memory.recordLesson(pId, "network", "t", "regra de rede").empty());

    taskforge::memory::MemoryBriefInfo info;
    const std::string first = memory.buildBrief(pId, "pipeline", {"design"}, {}, 2000,
                                                true, false, &info);
    CHECK(first.find("regra de design") != std::string::npos);
    CHECK(first.find("regra de rede") == std::string::npos);
    const std::string cached = memory.buildBrief(pId, "pipeline", {"design"}, {}, 2000,
                                                 true, false, nullptr);
    CHECK(cached == first);

    CHECK(!memory.recordLesson(pId, "design", "t", "segunda regra de design").empty());
    const std::string refreshed = memory.buildBrief(pId, "pipeline", {"design"}, {}, 2000,
                                                    true, false, nullptr);
    CHECK(refreshed.find("segunda regra de design") != std::string::npos);

    {
        taskforge::memory::MemoryStore other((root / "memory.db").string());
        std::string otherError;
        CHECK(other.open(otherError));
        CHECK(!other.recordLesson("project:" + pId, "design", "t",
                                  "terceira regra de design").empty());
        other.close();
    }
    const std::string crossProcess = memory.buildBrief(pId, "pipeline", {"design"}, {}, 2000,
                                                       true, false, nullptr);
    CHECK(crossProcess.find("terceira regra de design") != std::string::npos);

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(root, ec);
}

TEST(memory_maintenance_config_and_background_run) {
    using taskforge::memory::MemoryEpisodeRecord;
    using taskforge::memory::MemoryMaintenanceConfig;
    using taskforge::memory::MemoryService;
    using taskforge::memory::maintenanceConfigFromJson;

    taskforge::Json raw = taskforge::Json::object();
    raw["consolidationMode"] = "idle";
    raw["consolidationIdleSeconds"] = 15;
    raw["consolidationEpisodeThreshold"] = 7;
    raw["consolidationDormantDays"] = 42;
    raw["deduplicate"] = false;
    const MemoryMaintenanceConfig parsed = maintenanceConfigFromJson(raw);
    CHECK(parsed.enabled);
    CHECK(parsed.mode == "idle");
    CHECK(parsed.idleSeconds == 15);
    CHECK(parsed.episodeThreshold == 7);
    CHECK(parsed.options.dormantAfterDays == 42);
    CHECK(!parsed.options.deduplicate);

    taskforge::Json legacy = taskforge::Json::object();
    legacy["consolidationEnabled"] = true;
    CHECK(maintenanceConfigFromJson(legacy).mode == "idle");
    taskforge::Json invalid = taskforge::Json::object();
    invalid["consolidationMode"] = "always";
    const MemoryMaintenanceConfig invalidParsed = maintenanceConfigFromJson(invalid);
    CHECK(!invalidParsed.enabled && invalidParsed.mode == "off");

    const fs::path dir = makeTempDir("memory-maintenance");
    const fs::path db = dir / "memory.db";
    const std::string pId = "memory-maintenance-test";
    auto& memory = MemoryService::getInstance();
    memory.closeProject(pId);
    CHECK(memory.configure(pId, true, db.string()));

    MemoryMaintenanceConfig config;
    config.enabled = true;
    config.mode = "after_episodes";
    config.episodeThreshold = 1;
    config.options.dormantAfterDays = 30;
    CHECK(memory.configureMaintenance(pId, config));
    auto status = memory.maintenanceStatus(pId);
    CHECK(status.value("enabled", false));
    CHECK(status.value("mode", std::string()) == "after_episodes");
    CHECK(status.value("runs", 0LL) == 0);

    MemoryEpisodeRecord episode;
    episode.scopeId = "project:" + pId;
    episode.runId = "run-maintenance";
    episode.nodeId = "agent-maintenance";
    episode.kind = "agent_success";
    episode.content = "episodio de manutencao";
    episode.outcome = "success";
    CHECK(!memory.recordEpisode(pId, episode).empty());

    bool ran = false;
    for (int i = 0; i < 200; ++i) {
        status = memory.maintenanceStatus(pId);
        if (status.value("runs", 0LL) >= 1) {
            ran = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(ran);
    status = memory.maintenanceStatus(pId);
    CHECK(status.value("runs", 0LL) >= 1);
    CHECK(status.value("lastReason", std::string()) == "after_episodes");
    CHECK(status.contains("lastReport"));
    CHECK(status["lastReport"].is_object());

    // A rodada manual tambem atualiza o mesmo estado observavel.
    std::string error;
    const taskforge::Json report = memory.runMaintenanceOnce(pId, "manual-test", error);
    CHECK(error.empty());
    CHECK(report.is_object());
    status = memory.maintenanceStatus(pId);
    CHECK(status.value("runs", 0LL) >= 2);
    CHECK(status.value("lastReason", std::string()) == "manual-test");

    memory.closeProject(pId);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(memory_search_respects_domains_limit_and_records_consulted_hits) {
    using taskforge::memory::MemoryStore;
    using taskforge::memory::MemoryHitRef;
    const fs::path dir = makeTempDir("memory-search");
    MemoryStore store((dir / "memory.db").string());
    std::string error;
    CHECK(store.open(error));
    CHECK(store.ensureScope("project:busca", "project", "", "busca"));

    const std::string alpha = store.recordLesson("project:busca", "alpha", "manual", "REGRA-ALPHA", "seed");
    const std::string beta = store.recordLesson("project:busca", "beta", "manual", "REGRA-BETA", "seed");
    CHECK(!alpha.empty() && !beta.empty());

    const std::string root = store.ensureNode("project:busca", "node-search-root", "project", "Projeto Busca");
    const std::string a = store.ensureNode("project:busca", "node-search-a", "library", "Biblioteca Alfa");
    const std::string b = store.ensureNode("project:busca", "node-search-b", "library", "Biblioteca Beta");
    const std::string expired = store.ensureNode("project:busca", "node-search-exp", "library", "Biblioteca Expirada");
    CHECK(!root.empty() && !a.empty() && !b.empty() && !expired.empty());

    taskforge::Json metaA = taskforge::Json::object();
    metaA["domain"] = "alpha";
    taskforge::Json metaB = taskforge::Json::object();
    metaB["domain"] = "beta";
    CHECK(!store.recordEdge("project:busca", root, a, "USES", taskforge::Json(),
                            "2020-01-01T00:00:00Z", "", 0.8, "active", "test", "", metaA).empty());
    CHECK(!store.recordEdge("project:busca", root, b, "USES", taskforge::Json(),
                            "2020-01-01T00:00:00Z", "", 0.8, "active", "test", "", metaB).empty());
    CHECK(!store.recordEdge("project:busca", root, expired, "USES", taskforge::Json(),
                            "2020-01-01T00:00:00Z", "2020-01-02T00:00:00Z", 0.8, "active", "test", "", metaA).empty());

    // 1. Dominio restrito: so a licao de alpha aparece.
    std::vector<MemoryHitRef> hits;
    std::string result = store.searchContext("project:busca", "REGRA", 10, {"alpha"}, &hits);
    CHECK(result.find("REGRA-ALPHA") != std::string::npos);
    CHECK(result.find("REGRA-BETA") == std::string::npos);
    CHECK(hits.size() == 1 && hits[0].kind == "lesson");

    // 2. Limite total: uma licao, mesmo com duas correspondencias.
    hits.clear();
    result = store.searchContext("project:busca", "REGRA", 1, {}, &hits);
    const size_t firstLesson = result.find("[LICAO]");
    CHECK(firstLesson != std::string::npos);
    CHECK(result.find("[LICAO]", firstLesson + 1) == std::string::npos);
    CHECK(hits.size() == 1);

    // 3. Fato com metadata.domain autorizado; fato de outro dominio e fato expirado ficam de fora.
    hits.clear();
    result = store.searchContext("project:busca", "Biblioteca", 10, {"alpha"}, &hits);
    CHECK(result.find("Biblioteca Alfa") != std::string::npos);
    CHECK(result.find("Biblioteca Beta") == std::string::npos);
    CHECK(result.find("Biblioteca Expirada") == std::string::npos);
    CHECK(hits.size() == 1 && hits[0].kind == "fact");

    // 4. Agente sem restricao continua vendo os dois fatos validos.
    result = store.searchContext("project:busca", "Biblioteca", 10, {});
    CHECK(result.find("Biblioteca Alfa") != std::string::npos);
    CHECK(result.find("Biblioteca Beta") != std::string::npos);
    CHECK(result.find("Biblioteca Expirada") == std::string::npos);

    // 5. Memoria descoberta por busca e consultada, mas ainda nao citada.
    CHECK(store.recordConsultedHits("project:busca", "run-search", "node-x",
                                    {MemoryHitRef{alpha, "lesson"}}) == 1);
    auto summary = store.hitSummary("project:busca");
    CHECK(summary["injected"] == 0);
    CHECK(summary["consulted"] == 1);
    CHECK(summary["used"] == 0);
    CHECK(summary["usedInjected"] == 0);
    CHECK(summary["citedFromSearch"] == 0);

    // 6. Memoria injetada e depois consultada atualiza a mesma linha, sem duplicar.
    CHECK(store.recordHit("project:busca", "run-2", "node-y", alpha, "lesson", true, false));
    CHECK(store.recordConsultedHits("project:busca", "run-2", "node-y",
                                    {MemoryHitRef{alpha, "lesson"}}) == 1);
    summary = store.hitSummary("project:busca");
    CHECK(summary["injected"] == 1);
    CHECK(summary["consulted"] == 2);
    CHECK(summary["used"] == 0);

    // 7. Citacao do brief e citacao da busca sao contadas separadamente.
    CHECK(store.markHitsUsed("project:busca", "run-2", "node-y", {alpha}) == 1);
    summary = store.hitSummary("project:busca");
    CHECK(summary["used"] == 1);
    CHECK(summary["citedFromBrief"] == 1);
    CHECK(summary["citedFromSearch"] == 0);
    CHECK(store.markHitsUsed("project:busca", "run-search", "node-x", {alpha}) == 1);
    summary = store.hitSummary("project:busca");
    CHECK(summary["used"] == 2);
    CHECK(summary["citedFromBrief"] == 1);
    CHECK(summary["citedFromSearch"] == 1);

    store.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// ---------------------------------------------------------------------------
// MCP (stdio real contra um servidor Python minimo)
// ---------------------------------------------------------------------------
TEST(mcp_stdio_roundtrip) {
    const char* py = taskforge::platform::commandExists("python") ? "python" : (taskforge::platform::commandExists("python3") ? "python3" : nullptr);
    if (!py) { std::cout << "  (python ausente: teste ignorado)" << std::endl; return; }
    taskforge::mcp::McpServerConfig cfg;
    cfg.id = "fake";
    cfg.transport = taskforge::mcp::McpTransportType::Stdio;
    cfg.command = py;
    cfg.args = {(fs::path("CppCore") / "tests" / "e2e" / "fake_mcp_server.py").string()};

    taskforge::mcp::McpClient client;
    auto tools = client.listTools(cfg, 15000);
    CHECK(tools.size() == 1 && tools[0].name == "echo");
    auto res = client.callTool(cfg, "echo", {{"text", "ola"}}, 15000);
    CHECK(res.success && !res.isError);
    CHECK(res.content == "eco: ola");

    taskforge::mcp::McpServerConfig mock;
    mock.id = "mock-x";
    mock.command = "mock";
    CHECK(client.callTool(mock, "read_file", {}, 1000).content.find("simulada") != std::string::npos);
#ifdef _WIN32
    // npx/npm/uvx viram cmd.exe no Windows. Argumentos com metacaracteres devem ser RECUSADOS sem spawn:
    // configs MCP vivem em arquivos de projeto e nao podem injetar comandos.
    taskforge::mcp::McpServerConfig evil;
    evil.id = "evil";
    evil.transport = taskforge::mcp::McpTransportType::Stdio;
    evil.command = "npx";
    evil.args = {"-y", "a\" & calc & \"b"};
    auto refused = client.callTool(evil, "x", {}, 2000);
    CHECK(refused.isError && !refused.success);
    CHECK(refused.errorCode == "invalid_arg");   // codigo estavel para o i18n do frontend
#endif
    // Transporte HTTP do MCP: http:// ou endereco interno e RECUSADO pela politica ANTES de conectar
    // (sempre falha, nunca finge sucesso; nenhuma conexao e tentada).
    taskforge::mcp::McpServerConfig sseNoServer;
    sseNoServer.id = "remote";
    sseNoServer.transport = taskforge::mcp::McpTransportType::Sse;
    sseNoServer.url = "http://127.0.0.1:1/mcp";
    auto bad = client.callTool(sseNoServer, "x", {}, 3000);
    CHECK(bad.isError && !bad.success);
    CHECK(bad.errorMessage.find("https") != std::string::npos);   // recusada pela politica, nao por falha de transporte
    CHECK(bad.errorCode == "url_not_https");
    taskforge::mcp::McpServerConfig rebind;
    rebind.id = "rebind";
    rebind.transport = taskforge::mcp::McpTransportType::Sse;
    rebind.url = "https://api.exemplo.com:8443/mcp";   // porta que nao e 443
    auto badPort = client.callTool(rebind, "x", {}, 3000);
    CHECK(badPort.isError && !badPort.success);
    CHECK(badPort.errorMessage.find("443") != std::string::npos);
    CHECK(badPort.errorCode == "url_bad_port");

    // listTools devolve o codigo estavel via McpErrorInfo; host interno e recusado (DNS rebinding).
    taskforge::mcp::McpServerConfig internal;
    internal.id = "internal";
    internal.transport = taskforge::mcp::McpTransportType::Sse;
    internal.url = "https://127.0.0.1:443/mcp";
    taskforge::mcp::McpErrorInfo info;
    CHECK(client.listTools(internal, 2000, &info).empty());
    CHECK(!info.empty() && info.codeName() == std::string("url_non_public_host"));
    CHECK(info.detail.find("127.0.0.1") != std::string::npos);

    // URL vazia no transporte HTTP: codigo proprio.
    taskforge::mcp::McpServerConfig noUrl;
    noUrl.id = "sem-url";
    noUrl.transport = taskforge::mcp::McpTransportType::Sse;
    noUrl.url = "";
    auto noUrlRes = client.callTool(noUrl, "x", {}, 1000);
    CHECK(noUrlRes.isError && noUrlRes.errorCode == "url_empty");
}


// ---------------------------------------------------------------------------
// Busca no projeto
// ---------------------------------------------------------------------------
static void writeFile(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << content;
}

static const char* kSearchPipeline = R"({
  "version": "1", "metadata": {"graphName": "Principal", "description": "Pipeline de teste"},
  "nodes": [
    {"id": "n_fila", "label": "Fila Buffer", "type": "static", "parameters": {"capacidade": 128},
     "customLambdaBody": "// consome itens da fila"},
    {"id": "n_llm", "label": "Decis\u00e3o do LLM", "type": "condition", "customLambdaBody": "return 0;"},
    {"id": "n_visao", "label": "Vis\u00e3o Paralela", "type": "subflow",
     "childGraph": {"nodes": [
        {"id": "n_filtro", "label": "Filtro de Imagem", "type": "static", "customLambdaBody": "aplica o kernel gaussiano"}
     ], "edges": []}},
    {"id": "n_agente", "label": "Agente Revisor", "type": "agent",
     "agentSettings": {"model": {"provider": "deepseek", "promptTemplate": "Valide o SVG gerado e corrija os erros de tipografia"}}}
  ], "edges": []})";

TEST(search_tokenize_folds_accents_and_splits_identifiers) {
    using namespace taskforge::search;
    CHECK(foldText("Decisão") == "decisao");
    CHECK(foldText("Ç" "AÇÃO") == "cacao");
    auto t = tokenize("validarSvg snake_case");
    CHECK(t.size() == 4);
    CHECK(t[0] == "validar" && t[1] == "svg" && t[2] == "snake" && t[3] == "case");
    // plurais e acentos convergem para o mesmo termo
    CHECK(tokenize("Opera\xC3\xA7\xC3\xB5""es")[0] == tokenize("operacao")[0]);
    CHECK(tokenize("itens")[0] == tokenize("item")[0]);
    CHECK(tokenize("o a de the of").empty()); // stopwords
}

TEST(search_finds_nodes_subflows_and_agent_prompts) {
    using namespace taskforge::search;
    auto root = makeTempDir("search");
    writeFile(root / "pipelines" / "main.json", kSearchPipeline);
    ProjectSearchIndex idx;
    auto st = idx.refresh(root.string(), {{"main", "Pipeline Principal", "pipelines/main.json"}});
    CHECK(st.rebuilt && st.filesTotal == 1 && st.filesReindexed == 1);
    CHECK(st.documents == 6); // pipeline + 4 vertices + 1 vertice do subfluxo

    auto hits = idx.query("fila");
    CHECK(!hits.empty() && hits[0].nodeId == "n_fila");

    // sem acento acha com acento; sinonimo (decisao ~ condicao)
    hits = idx.query("decisao llm");
    CHECK(!hits.empty() && hits[0].nodeId == "n_llm");
    hits = idx.query("condicao");
    CHECK(!hits.empty() && hits[0].nodeId == "n_llm");

    // vertice dentro de subfluxo traz o caminho
    hits = idx.query("filtro imagem");
    CHECK(!hits.empty() && hits[0].nodeId == "n_filtro");
    CHECK(hits[0].nodePath.size() == 1 && hits[0].nodePath[0] == "n_visao");
    CHECK(hits[0].subtitle.find("Vis") != std::string::npos);

    // texto do prompt do agente, com snippet mostrando a linha que casou
    hits = idx.query("tipografia svg");
    CHECK(!hits.empty() && hits[0].nodeId == "n_agente");
    CHECK(hits[0].snippet.find("tipografia") != std::string::npos);

    // prefixo (digitando) e erro de digitacao
    hits = idx.query("agen");
    CHECK(!hits.empty() && hits[0].nodeId == "n_agente");
    hits = idx.query("revizor");
    CHECK(!hits.empty() && hits[0].nodeId == "n_agente");

    CHECK(idx.query("zzzqqq").empty());
    fs::remove_all(root);
}

TEST(search_indexes_skills_of_the_workspace) {
    using namespace taskforge::search;
    auto root = makeTempDir("search-skill");
    writeFile(root / ".workspace" / "skills" / "svg-validator" / "SKILL.md",
              "---\nname: svg-validator\ndescription: Valida a tipografia de arquivos SVG\n---\n# Passos\nConfira as fontes.\n");
    ProjectSearchIndex idx;
    idx.refresh(root.string(), {});
    auto hits = idx.query("validar tipografia");
    CHECK(!hits.empty() && hits[0].kind == "skill" && hits[0].title == "svg-validator");
    fs::remove_all(root);
}

TEST(search_reindexes_only_when_the_project_hash_changes) {
    using namespace taskforge::search;
    auto root = makeTempDir("search-hash");
    writeFile(root / "pipelines" / "main.json", kSearchPipeline);
    writeFile(root / "pipelines" / "segundo.json",
              R"({"nodes":[{"id":"x1","label":"Exportador PDF","type":"static"}],"edges":[]})");
    std::vector<PipelineSource> src = {{"main", "Principal", "pipelines/main.json"}};

    ProjectSearchIndex idx;
    auto a = idx.refresh(root.string(), src);
    CHECK(a.rebuilt && a.filesTotal == 2 && a.filesReindexed == 2);
    // todos os pipelines da pasta entram, mesmo fora do manifesto
    CHECK(!idx.query("exportador").empty());

    auto b = idx.refresh(root.string(), src);
    CHECK(!b.rebuilt && b.filesReindexed == 0 && b.projectHash == a.projectHash);

    // muda so um arquivo: so ele e reindexado e o hash do projeto muda
    writeFile(root / "pipelines" / "segundo.json",
              R"({"nodes":[{"id":"x1","label":"Gerador Relatorio","type":"static"}],"edges":[]})");
    auto c = idx.refresh(root.string(), src);
    CHECK(c.rebuilt && c.filesReindexed == 1 && c.projectHash != a.projectHash);
    CHECK(idx.query("exportador").empty());
    CHECK(!idx.query("relatorio").empty());

    // outra instancia (reinicio do aplicativo) reaproveita o cache em disco
    ProjectSearchIndex fresh;
    auto d = fresh.refresh(root.string(), src);
    CHECK(d.filesReindexed == 0 && d.projectHash == c.projectHash);
    CHECK(!fresh.query("relatorio").empty());

    // arquivo removido sai do indice
    fs::remove(root / "pipelines" / "segundo.json");
    auto e = idx.refresh(root.string(), src);
    CHECK(e.rebuilt && e.filesTotal == 1);
    CHECK(idx.query("relatorio").empty());
    fs::remove_all(root);
}

TEST(search_synonym_response_is_validated) {
    using namespace taskforge::search;
    const std::string reply =
        "Claro! Aqui esta:\n```json\n{\"groups\": [[\"queue\", \"cola\", \"Fila\", \"duas palavras\", 7],"
        " [\"solo\"], \"x\", [\"database\", \"base-de-dados\", \"banco\", \"<script>\"]]}\n```";
    auto g = parseSynonymResponse(reply);
    CHECK(g.size() == 2);                    // o grupo de uma palavra e o item nao-lista caem
    CHECK(g[0].size() == 3 && g[0][0] == "queue" && g[0][2] == "fila");   // frase, numero: descartados; caixa baixa
    CHECK(g[1].size() == 2 && g[1][1] == "banco");   // "base-de-dados" (varias palavras) e "<script>" caem
    CHECK(parseSynonymResponse("sem json nenhum").empty());
    CHECK(parseSynonymResponse("{\"groups\": 5}").empty());
}

TEST(search_installed_synonyms_expand_queries) {
    using namespace taskforge::search;
    auto dir = makeTempDir("synonyms");
    setSynonymDirForTesting(dir.string());
    CHECK(!hasSynonymFile("es-ES"));

    auto root = makeTempDir("search-syn");
    writeFile(root / "pipelines" / "main.json",
              R"({"nodes":[{"id":"a","label":"Cola de mensajes","type":"static"}],"edges":[]})");
    ProjectSearchIndex idx;
    idx.refresh(root.string(), {{"main", "Principal", "pipelines/main.json"}});
    CHECK(idx.query("queue").empty());      // sem dicionario, "queue" nao chega a "cola"

    std::string err;
    CHECK(writeSynonymFile("es-ES", "teste/modelo", {{"queue", "cola", "buffer"}, {"error", "fallo"}}, &err));
    CHECK(hasSynonymFile("es-ES"));
    auto hits = idx.query("queue");         // o dicionario do idioma instalado liga ingles e espanhol
    CHECK(!hits.empty() && hits[0].nodeId == "a");
    CHECK(!writeSynonymFile("../fora", "m", {{"a", "b"}}, &err));   // idioma invalido nao grava fora da pasta

    setSynonymDirForTesting("");
    fs::remove_all(dir);
    fs::remove_all(root);
}

TEST(search_studio_default_model_comes_from_the_environment) {
    using namespace taskforge::search;
    auto setv = [](const char* k, const char* v) {
#ifdef _WIN32
        _putenv_s(k, v);
#else
        if (*v) setenv(k, v, 1); else unsetenv(k);
#endif
    };
    const char* vars[] = {"ARESTRIX_DEFAULT_PROVIDER", "ARESTRIX_DEFAULT_MODEL", "DEEPSEEK_API_KEY", "OPENAI_API_KEY",
                          "ANTHROPIC_API_KEY", "GEMINI_API_KEY", "GROQ_API_KEY", "LOCAL_LLM_BASE_URL"};
    std::vector<std::pair<std::string, std::string>> saved;
    for (auto v : vars) { const char* c = std::getenv(v); saved.push_back({v, c ? c : ""}); setv(v, ""); }

    CHECK(!studioDefaultModel().has_value());                        // nada configurado
    setv("OPENAI_API_KEY", "x");
    auto m = studioDefaultModel();
    CHECK(m && m->provider == "openai" && !m->model.empty());       // primeiro provedor com chave
    setv("ARESTRIX_DEFAULT_PROVIDER", "local");
    CHECK(!studioDefaultModel().has_value());                        // local exige o nome do modelo
    setv("ARESTRIX_DEFAULT_MODEL", "llama3");
    m = studioDefaultModel();
    CHECK(m && m->provider == "local" && m->model == "llama3");      // escolha explicita do usuario

    setv("ARESTRIX_DEFAULT_PROVIDER", "auto");                       // "auto" = nao definido
    setv("ARESTRIX_DEFAULT_MODEL", "auto");
    m = studioDefaultModel();
    CHECK(m && m->provider == "openai" && m->model != "auto");

    for (auto& [k, v] : saved) setv(k.c_str(), v.c_str());
}

// ---------------------------------------------------------------------------
// Switch sem codigo (regras por palavras e decisao por modelo)
// ---------------------------------------------------------------------------
TEST(decision_keywords_ignore_accents_case_and_respect_word_boundaries) {
    using namespace taskforge::rt;
    std::vector<std::vector<std::string>> rules = {{"aprovado", "tudo certo"}, {"erro", "falha cr\xC3\xADtica"}};
    CHECK(pickByKeywords("STATUS: APROVADO.", rules, 2) == 0);
    CHECK(pickByKeywords("Revis\xC3\xA3o: tudo CERTO por aqui", rules, 2) == 0);   // frase, caixa mista
    CHECK(pickByKeywords("houve uma FALHA CRITICA", rules, 2) == 1);              // sem acento casa com acento
    CHECK(pickByKeywords("um terror de relatorio", rules, 2) == 2);              // "erro" dentro de "terror" nao casa
    CHECK(pickByKeywords("nada relevante", rules, 2) == 2);                      // default
    CHECK(pickByKeywords("aprovado mas com erro", rules, 2) == 0);               // ganha a ordem dos casos
}

TEST(decision_model_reply_is_matched_to_a_label) {
    using namespace taskforge::rt;
    std::vector<std::string> labels = {"alto", "m\xC3\xA9" "dio", "baixo", "default"};
    CHECK(matchLabel("alto", labels, 3) == 0);
    CHECK(matchLabel("  \"Medio\".\n", labels, 3) == 1);                        // aspas, caixa, acento
    CHECK(matchLabel("Acho que o caminho e baixo.", labels, 3) == 2);            // rotulo dentro de uma frase
    CHECK(matchLabel("nao sei dizer", labels, 3) == 3);                          // nao reconhecida: default
    std::vector<std::string> overlap = {"erro", "erro grave", "default"};
    CHECK(matchLabel("e um erro grave", overlap, 2) == 1);                       // o rotulo mais longo vence

    std::string prompt = decisionUserPrompt("Classifique o risco.", labels, "texto do relatorio");
    CHECK(prompt.find("Classifique o risco.") != std::string::npos);
    CHECK(prompt.find("- baixo") != std::string::npos);
    CHECK(prompt.find("none of the others fits") != std::string::npos);          // o default e explicado ao modelo
    CHECK(prompt.find("texto do relatorio") != std::string::npos);
}

TEST(decision_rules_read_previous_output_or_a_file) {
    using namespace taskforge::rt;
    auto root = makeTempDir("decide");
    fs::path oldCwd = fs::current_path();
    fs::current_path(root);                       // o workspace do runtime e o diretorio atual

    const std::string spec = R"({"mode":"rules","labels":["aprovado","reprovado","default"],
        "rules":[["aprovado"],["reprovado","rejeitado"]],
        "source":{"kind":"previous","path":"","from":["agente_a"]}})";

    // sem saida do vertice anterior: erro explicito, nunca um desvio silencioso
    bool threw = false;
    try { decideCase("sw", "Roteador", spec); } catch (const std::exception&) { threw = true; }
    CHECK(threw);

    writeFile(root / ".arestrix" / "out" / "agente_a.txt", "Resultado: REJEITADO por inconsistencias.");
    CHECK(decideCase("sw", "Roteador", spec) == 1);

    writeFile(root / ".arestrix" / "out" / "agente_a.txt", "Sem conclusao.");
    CHECK(decideCase("sw", "Roteador", spec) == 2);                              // default

    // entrada por arquivo do projeto, confinada ao workspace
    writeFile(root / "report" / "audit.txt", "STATUS: APROVADO");
    const std::string fileSpec = R"({"mode":"rules","labels":["aprovado","reprovado","default"],
        "rules":[["aprovado"],["reprovado"]],"source":{"kind":"file","path":"report/audit.txt"}})";
    CHECK(decideCase("sw", "Roteador", fileSpec) == 0);
    const std::string escape = R"({"mode":"rules","labels":["a","default"],"rules":[["a"]],
        "source":{"kind":"file","path":"../fora.txt"}})";
    threw = false;
    try { decideCase("sw", "Roteador", escape); } catch (const std::exception&) { threw = true; }
    CHECK(threw);

    fs::current_path(oldCwd);
    fs::remove_all(root);
}

TEST(generator_switch_without_code_calls_the_runtime_decision) {
    auto base = tutorialGraph();
    json schema = base.toJson();
    json& nodes = schema["nodes"];
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i]["id"] != "cond") continue;
        nodes[i]["type"] = "switch";
        nodes[i]["customLambdaBody"] = "";
        nodes[i]["outputs"] = json::array({
            json{{"id", "b0"}, {"name", "aprovado"}, {"direction", "output"}, {"type", "flow"}, {"dataType", ""}, {"conditionBranchIndex", 0}},
            json{{"id", "b1"}, {"name", "reprovado"}, {"direction", "output"}, {"type", "flow"}, {"dataType", ""}, {"conditionBranchIndex", 1}},
            json{{"id", "b2"}, {"name", "default"}, {"direction", "output"}, {"type", "flow"}, {"dataType", ""}, {"conditionBranchIndex", 2}}});
        nodes[i]["switchSettings"] = json{{"mode", "model"}, {"instruction", "Decida pelo relatorio."},
                                          {"source", {{"kind", "previous"}}}, {"rules", json::object()}};
    }
    taskforge::core::Graph g;
    g.fromJson(schema);
    std::string src = taskforge::compiler::TaskflowGenerator::generateSource(g);
    CHECK(src.find("taskforge::rt::decideCase(\"cond\"") != std::string::npos);
    CHECK(src.find("\"labels\":[\"aprovado\",\"reprovado\",\"default\"]") != std::string::npos);
    CHECK(src.find("\"from\":[\"jev\"]") != std::string::npos);                   // o vertice anterior alimenta a decisao
    CHECK(src.find("\"provider\":\"deepseek\"") != std::string::npos);            // modelo herdado dos padroes globais
    CHECK(src.find("\"instruction\":\"Decida pelo relatorio.\"") != std::string::npos);
    CHECK(src.find("arx_case = arx_cases - 1;") != std::string::npos);            // o fallback para o default continua

    // modo "rules": palavras por porta, sem modelo no spec
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i]["id"] == "cond")
            nodes[i]["switchSettings"] = json{{"mode", "rules"}, {"source", {{"kind", "file"}, {"path", "audit.txt"}}},
                                              {"rules", {{"b0", "aprovado, tudo certo"}, {"b1", "reprovado;rejeitado"}}}};
    taskforge::core::Graph g2;
    g2.fromJson(schema);
    std::string src2 = taskforge::compiler::TaskflowGenerator::generateSource(g2);
    CHECK(src2.find("\"rules\":[[\"aprovado\",\"tudo certo\"],[\"reprovado\",\"rejeitado\"]]") != std::string::npos);
    CHECK(src2.find("\"path\":\"audit.txt\"") != std::string::npos);
    auto callPos = src2.find("decideCase(\"cond\"");
    auto callEnd = src2.find(");", callPos);
    CHECK(callPos != std::string::npos && src2.substr(callPos, callEnd - callPos).find("\"provider\"") == std::string::npos);   // regras nao usam modelo
}

// ---------------------------------------------------------------------------
// MCP para agentes (ferramentas de servidores de .workspace/mcps)
// ---------------------------------------------------------------------------
static void setTestEnv(const char* k, const char* v) {
#ifdef _WIN32
    _putenv_s(k, v);
#else
    if (*v) setenv(k, v, 1); else unsetenv(k);
#endif
}

TEST(mcp_accepts_http_headers_and_streamable_http_transport) {
    using taskforge::mcp::McpServerConfig;
    using taskforge::mcp::McpTransportType;
    const fs::path dir = makeTempDir("mcp-http-headers");
    setTestEnv("ARX_TEST_KEENABLE_KEY", "segredo-de-teste");
    fs::create_directories(dir / ".workspace" / "mcps");
    {
        std::ofstream f(dir / ".workspace" / "mcps" / "keenable.json", std::ios::binary | std::ios::trunc);
        f << R"({"id":"keenable","name":"Keenable","url":"https://api.keenable.ai/mcp",
                  "headers":{"X-API-Key":"${ARX_TEST_KEENABLE_KEY}"},"isEnabled":true})";
    }

    // Sem "transport", uma URL implica Streamable HTTP; headers aceitam ${VARIAVEL}.
    auto cfg = taskforge::rt::McpToolbox::loadServerConfig(dir, "keenable");
    CHECK(cfg.transport == McpTransportType::Sse);
    CHECK(cfg.headers.size() == 1);
    CHECK(cfg.headers["X-API-Key"] == "segredo-de-teste");

    // O mesmo resolvedor e usado pelo registro global (teste/playground da UI).
    McpServerConfig raw;
    raw.headers["X-API-Key"] = "${ARX_TEST_KEENABLE_KEY}";
    auto expanded = taskforge::mcp::McpClient::expandConfig(raw);
    CHECK(expanded.headers["X-API-Key"] == "segredo-de-teste");

    // Header com quebra de linha e recusado antes de qualquer conexao.
    McpServerConfig bad;
    bad.id = "bad-header";
    bad.transport = McpTransportType::Sse;
    bad.url = "https://example.com/mcp";
    bad.headers["X-Test"] = "ok\r\nInjected: 1";
    taskforge::mcp::McpClient client;
    auto res = client.callTool(bad, "x", {}, 1000);
    CHECK(res.isError && res.errorCode == "invalid_header");

    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST(mcp_keenable_live_optional) {
    if (!std::getenv("ARX_TEST_KEENABLE")) {
        std::cout << "  (ARX_TEST_KEENABLE ausente: teste de rede ignorado)" << std::endl;
        return;
    }
    taskforge::mcp::McpServerConfig cfg;
    cfg.id = "keenable-live";
    cfg.transport = taskforge::mcp::McpTransportType::Sse;
    cfg.url = "https://api.keenable.ai/mcp";
    taskforge::mcp::McpClient client;
    taskforge::mcp::McpErrorInfo info;
    auto tools = client.listTools(cfg, 20000, &info);
    CHECK(!tools.empty());
    bool hasSearch = false, hasFetch = false;
    for (const auto& t : tools) {
        if (t.name == "search_web_pages") hasSearch = true;
        if (t.name == "fetch_page_content") hasFetch = true;
    }
    CHECK(hasSearch && hasFetch);
    auto res = client.callTool(cfg, "search_web_pages", {{"query", "teorema de Pitagoras"}}, 60000);
    CHECK(res.success && !res.isError);
    CHECK(!res.content.empty());
}

TEST(mcp_toolbox_expands_env_references_and_names_tools) {
    using taskforge::rt::McpToolbox;
    setTestEnv("ARX_TEST_REF", "valor-ok");
    CHECK(McpToolbox::expandEnv("a-${ARX_TEST_REF}-b") == "a-valor-ok-b");
    CHECK(McpToolbox::expandEnv("sem referencia $ e ${ invalido") == "sem referencia $ e ${ invalido");
    setTestEnv("ARX_TEST_UNSET2", "");
    CHECK(McpToolbox::expandEnv("${ARX_TEST_UNSET2:-python}") == "python");           // padrao quando ausente
    CHECK(McpToolbox::expandEnv("${ARX_TEST_REF:-python}") == "valor-ok");            // a variavel vence o padrao
    setTestEnv("ARX_TEST_REF", "");
    bool threw = false;
    try { McpToolbox::expandEnv("${ARX_TEST_REF}"); } catch (const std::exception& e) {
        threw = std::string(e.what()).find("ARX_TEST_REF") != std::string::npos;   // o erro diz QUAL variavel falta
    }
    CHECK(threw);

    CHECK(McpToolbox::agentToolName("clientes", "lookup_customer") == "mcp__clientes__lookup_customer");
    CHECK(McpToolbox::agentToolName("meu servidor", "a.b") == "mcp__meu_servidor__a_b");
    std::string longName = McpToolbox::agentToolName(std::string(40, 's'), std::string(60, 't'));
    CHECK(longName.size() <= 64 && longName.rfind("mcp__", 0) == 0);
    CHECK(longName != McpToolbox::agentToolName(std::string(40, 's'), std::string(59, 't') + "u"));   // truncar nao pode colidir
}

TEST(mcp_toolbox_loads_project_servers_and_runs_tools) {
    using taskforge::rt::McpToolbox;
    const char* py = taskforge::platform::commandExists("python") ? "python" : (taskforge::platform::commandExists("python3") ? "python3" : nullptr);
    if (!py) { std::cout << "  (python ausente: teste ignorado)" << std::endl; return; }

    auto root = makeTempDir("mcptools");
    fs::path script = fs::absolute(fs::path("CppCore") / "tests" / "e2e" / "fake_mcp_server.py");
    setTestEnv("ARX_TEST_MCP_SCRIPT", script.string().c_str());
    // a configuracao do projeto referencia a variavel; o caminho real nunca fica no arquivo
    writeFile(root / ".workspace" / "mcps" / "eco.json",
              std::string("{\"id\":\"eco\",\"name\":\"Eco\",\"transport\":\"stdio\",\"command\":\"") + py +
              "\",\"args\":[\"${ARX_TEST_MCP_SCRIPT}\"],\"env\":{},\"isEnabled\":true}");
    writeFile(root / ".workspace" / "mcps" / "off.json", R"({"id":"off","command":"python","isEnabled":false})");
    writeFile(root / ".workspace" / "mcps" / "falta.json",
              R"({"id":"falta","command":"python","args":["${ARX_TEST_DEFINITELY_UNSET}"]})");

    McpToolbox box(root, {"eco"}, {});
    CHECK(box.definitions().size() == 1);
    CHECK(box.definitions()[0].name == "mcp__eco__echo");
    CHECK(box.owns("mcp__eco__echo") && !box.owns("read"));
    CHECK(box.definitions()[0].parameters["type"] == "object");
    auto res = box.call("mcp__eco__echo", json{{"text", "ola"}});
    CHECK(!res.isError && res.content == "eco: ola");
    CHECK(box.call("mcp__eco__nao_existe", json::object()).isError);

    McpToolbox filtered(root, {"eco"}, {"outra_ferramenta"});               // lista de permitidas sem a ferramenta
    CHECK(filtered.definitions().empty());

    auto fails = [&](const char* id) {
        try { McpToolbox b(root, {id}, {}); } catch (const std::exception&) { return true; }
        return false;
    };
    CHECK(fails("off"));            // desabilitado
    CHECK(fails("falta"));          // variavel de ambiente ausente
    CHECK(fails("inexistente"));    // servidor que o projeto nao tem
    CHECK(fails("../fuga"));        // identificador invalido

    fs::remove_all(root);
}

// ---------------------------------------------------------------------------
// Sessoes MCP persistentes (um processo por servidor, nao um por chamada)
// ---------------------------------------------------------------------------
static taskforge::mcp::McpServerConfig countingServer(const fs::path& countFile) {
    taskforge::mcp::McpServerConfig cfg;
    cfg.id = "counting";
    cfg.transport = taskforge::mcp::McpTransportType::Stdio;
    cfg.command = taskforge::platform::commandExists("python") ? "python" : "python3";
    cfg.args = {fs::absolute(fs::path("CppCore") / "tests" / "e2e" / "counting_mcp_server.py").string()};
    cfg.env["ARX_MCP_COUNT_FILE"] = countFile.string();
    return cfg;
}

static int countStarts(const fs::path& f) {
    std::ifstream in(f);
    std::string line;
    int n = 0;
    while (std::getline(in, line)) if (line.rfind("start", 0) == 0) ++n;
    return n;
}

TEST(mcp_sessions_are_persistent_and_recover) {
    using taskforge::mcp::McpClient;
    if (!taskforge::platform::commandExists("python") && !taskforge::platform::commandExists("python3")) {
        std::cout << "  (python ausente: teste ignorado)" << std::endl;
        return;
    }
    McpClient::shutdownSessions();
    auto root = makeTempDir("mcp-pool");
    auto cfg = countingServer(root / "starts.log");
    McpClient client;

    // varias chamadas, UM processo
    auto first = client.callTool(cfg, "pid", {}, 20000);
    CHECK(first.success && !first.isError);
    for (int i = 0; i < 5; ++i) CHECK(client.callTool(cfg, "pid", {}, 20000).content == first.content);
    CHECK(client.listTools(cfg, 20000).size() == 3);
    CHECK(countStarts(root / "starts.log") == 1);
    CHECK(McpClient::activeSessions() == 1);
    CHECK(client.callTool(cfg, "echo", {{"text", "oi"}}, 20000).content == "eco: oi");

    // threads em paralelo no mesmo servidor: serializadas, sem abrir outro processo
    std::atomic<int> ok{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t)
        threads.emplace_back([&] {
            taskforge::mcp::McpClient c;
            for (int i = 0; i < 5; ++i)
                if (c.callTool(cfg, "echo", {{"text", "x"}}, 20000).content == "eco: x") ++ok;
        });
    for (auto& th : threads) th.join();
    CHECK(ok == 40);
    CHECK(countStarts(root / "starts.log") == 1);

    // o servidor morre no meio de uma chamada: a chamada falha (nunca e repetida) e a proxima abre uma sessao nova
    auto died = client.callTool(cfg, "die", {}, 20000);
    CHECK(died.isError);
    auto after = client.callTool(cfg, "pid", {}, 20000);
    CHECK(after.success && !after.isError && after.content != first.content);
    CHECK(countStarts(root / "starts.log") == 2);

    // mudar a configuracao recria a sessao; encerrar tudo fecha os processos
    auto changed = cfg;
    changed.env["EXTRA"] = "1";
    auto third = client.callTool(changed, "pid", {}, 20000);
    CHECK(third.success && third.content != after.content);
    McpClient::shutdownSessions();
    CHECK(McpClient::activeSessions() == 0);

    fs::remove_all(root);
}

TEST(mcp_persistent_sessions_are_much_faster_than_one_process_per_call) {
    using taskforge::mcp::McpClient;
    if (!taskforge::platform::commandExists("python") && !taskforge::platform::commandExists("python3")) return;
    McpClient::shutdownSessions();
    auto root = makeTempDir("mcp-bench");
    auto cfg = countingServer(root / "starts.log");
    McpClient client;
    const int calls = 15;

    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < calls; ++i) {            // antes: um processo e um handshake por chamada
        client.callTool(cfg, "echo", {{"text", "x"}}, 20000);
        McpClient::shutdownSessions();
    }
    double perCall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < calls; ++i) client.callTool(cfg, "echo", {{"text", "x"}}, 20000);   // agora: sessao reaproveitada
    double persistent = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    McpClient::shutdownSessions();

    std::cout << "  " << calls << " chamadas: processo por chamada = " << perCall << " s, sessao persistente = " << persistent
              << " s (" << (persistent > 0 ? perCall / persistent : 0) << "x mais rapido)" << std::endl;
    CHECK(persistent * 3 < perCall);
    fs::remove_all(root);
}

// ---------------------------------------------------------------------------
// Vertice MCP (chamada direta de uma ferramenta, sem modelo de IA)
// ---------------------------------------------------------------------------
TEST(mcp_vertex_renders_arguments_from_the_input) {
    using namespace taskforge::rt;
    json args = {{"nome", "Oi {{input.cliente.nome}}!"}, {"id", "{{input.cliente.id}}"}, {"todo", "{{input}}"},
                 {"lista", json::array({"{{input.ativo}}", "fixo"})}, {"n", 7}};
    const std::string input = R"({"cliente":{"nome":"Ana","id":42},"ativo":true})";
    json out = renderMcpArguments(args, input);
    CHECK(out["nome"] == "Oi Ana!");
    CHECK(out["id"].is_number() && out["id"] == 42);              // referencia pura preserva o tipo
    CHECK(out["todo"] == input);
    CHECK(out["lista"][0].is_boolean() && out["lista"][0] == true && out["lista"][1] == "fixo");
    CHECK(out["n"] == 7);

    bool threw = false;
    try { renderMcpArguments(json{{"x", "{{input.nao_existe}}"}}, input); } catch (const std::exception&) { threw = true; }
    CHECK(threw);                                                  // campo ausente: erro claro, nunca valor vazio
    threw = false;
    try { renderMcpArguments(json{{"x", "{{input.a}}"}}, "texto solto"); } catch (const std::exception&) { threw = true; }
    CHECK(threw);                                                  // entrada nao JSON
    CHECK(renderMcpArguments(json{{"x", "{{input}}"}}, "texto solto")["x"] == "texto solto");
}

TEST(mcp_vertex_calls_a_tool_and_hands_the_result_to_the_next_vertex) {
    using namespace taskforge::rt;
    const char* py = taskforge::platform::commandExists("python") ? "python" : (taskforge::platform::commandExists("python3") ? "python3" : nullptr);
    if (!py) { std::cout << "  (python ausente: teste ignorado)" << std::endl; return; }
    taskforge::mcp::McpClient::shutdownSessions();

    auto root = makeTempDir("mcpvertex");
    fs::path oldCwd = fs::current_path();
    fs::path script = fs::absolute(fs::path("CppCore") / "tests" / "e2e" / "counting_mcp_server.py");
    setTestEnv("ARX_TEST_VERTEX_SCRIPT", script.string().c_str());
    fs::current_path(root);                                         // o workspace do runtime e o diretorio atual

    writeFile(root / ".workspace" / "mcps" / "eco.json",
              std::string("{\"id\":\"eco\",\"transport\":\"stdio\",\"command\":\"") + py +
              "\",\"args\":[\"${ARX_TEST_VERTEX_SCRIPT}\"],\"isEnabled\":true}");
    writeFile(root / "entrada.json", R"({"nome":"Ana","n":3})");

    // a entrada vem de um arquivo do projeto; o resultado vai para .arestrix/out e para um arquivo escolhido
    callMcpTool("v1", "Consultar", R"({"server":"eco","tool":"echo","arguments":{"text":"ola {{input.nome}}"},
        "source":{"kind":"file","path":"entrada.json"},"output":{"file":"saida/resultado.txt"}})");
    CHECK(taskforge::jsonutil::readFile(root / ".arestrix" / "out" / "v1.txt") == "eco: ola Ana");
    CHECK(taskforge::jsonutil::readFile(root / "saida" / "resultado.txt") == "eco: ola Ana");

    // o vertice seguinte (por exemplo um switch) enxerga o resultado como "saida do vertice anterior"
    callMcpTool("v2", "Repetir", R"({"server":"eco","tool":"echo","arguments":{"text":"[{{input}}]"},
        "source":{"kind":"previous","from":["v1"]},"output":{}})");
    CHECK(taskforge::jsonutil::readFile(root / ".arestrix" / "out" / "v2.txt") == "eco: [eco: ola Ana]");

    auto fails = [&](const std::string& spec) {
        try { callMcpTool("vx", "Falha", spec); } catch (const std::exception&) { return true; }
        return false;
    };
    CHECK(fails(R"({"server":"","tool":"echo"})"));                                          // sem servidor
    CHECK(fails(R"({"server":"nao_existe","tool":"echo","source":{"kind":"none"}})"));      // servidor ausente no projeto
    CHECK(fails(R"({"server":"eco","tool":"echo","arguments":{"t":"{{input.x}}"},"source":{"kind":"none"}})"));   // campo ausente
    CHECK(fails(R"({"server":"eco","tool":"echo","source":{"kind":"previous","from":["nunca_rodou"]}})"));       // sem saida anterior
    CHECK(fails(R"({"server":"eco","tool":"echo","source":{"kind":"none"},"output":{"file":"../fora.txt"}})"));  // fuga do projeto
    CHECK(fails(R"({"server":"eco","tool":"die","source":{"kind":"none"}})"));                                   // ferramenta falha: pipeline para

    // Idioma do agente: toolbox em ingles devolve o erro da ferramenta em ingles (fallback en do codigo estavel).
    taskforge::rt::McpToolbox enBox(root, {"eco"}, {}, taskforge::rt::RuntimeLang::En);
    auto died = enBox.call("mcp__eco__die", json::object());
    CHECK(died.isError);
    CHECK(died.content.find("failed to execute the MCP tool") != std::string::npos);
    CHECK(died.content.find("closed before answering") != std::string::npos);

    taskforge::mcp::McpClient::shutdownSessions();
    fs::current_path(oldCwd);
    fs::remove_all(root);
}

TEST(generator_mcp_vertex_calls_the_native_client) {
    auto base = tutorialGraph();
    json schema = base.toJson();
    json& nodes = schema["nodes"];
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i]["id"] != "a") continue;
        nodes[i]["type"] = "mcp";
        nodes[i]["customLambdaBody"] = "";
        nodes[i]["mcpSettings"] = json{{"server", "clientes"}, {"tool", "lookup_customer"},
                                       {"arguments", {{"email", "{{input.email}}"}}},
                                       {"source", {{"kind", "previous"}}}, {"output", {{"file", "workspace/cliente.json"}}}};
    }
    taskforge::core::Graph g;
    g.fromJson(schema);
    std::string src = taskforge::compiler::TaskflowGenerator::generateSource(g);
    CHECK(src.find("taskforge::rt::callMcpTool(\"a\"") != std::string::npos);
    CHECK(src.find("\"server\":\"clientes\"") != std::string::npos);
    CHECK(src.find("\"tool\":\"lookup_customer\"") != std::string::npos);
    CHECK(src.find("\"from\":[\"gen\"]") != std::string::npos);                        // o vertice anterior alimenta a entrada
    CHECK(src.find("\"file\":\"workspace/cliente.json\"") != std::string::npos);
    CHECK(src.find("task_gen.precede(task_a)") != std::string::npos);                  // continua sendo uma tarefa Taskflow normal
}

// ---------------------------------------------------------------------------
// Ferramentas nativas (servidores em C++ dentro do processo)
// ---------------------------------------------------------------------------
static taskforge::rt::ToolResult nativeCall(const fs::path& root, const std::string& server, const std::string& tool, const json& args) {
    return taskforge::native::call("arestrix." + server, tool, args, taskforge::native::Context{root});
}

TEST(native_registry_lists_the_servers_and_validates_calls) {
    namespace nat = taskforge::native;
    std::vector<std::string> ids;
    for (const auto& sv : nat::servers()) {
        ids.push_back(sv.id);
        CHECK(!sv.tools.empty() && sv.id.rfind("arestrix.", 0) == 0);
        for (const auto& t : sv.tools) CHECK(t.inputSchema["type"] == "object" && !t.description.empty() && (t.risk == "safe" || t.risk == "moderate" || t.risk == "high"));
    }
    for (const char* want : {"arquivos", "http", "dados", "tempo", "git", "sqlite"})
        CHECK(std::find(ids.begin(), ids.end(), std::string("arestrix.") + want) != ids.end());
    CHECK(std::find(ids.begin(), ids.end(), std::string("arestrix.memoria")) == ids.end());
    auto root = makeTempDir("native-reg");
    CHECK(nativeCall(root, "arquivos", "read_file", json::object()).isError);             // argumento obrigatorio ausente
    CHECK(nativeCall(root, "arquivos", "nao_existe", json::object()).isError);
    CHECK(nat::call("arestrix.inexistente", "x", json::object(), nat::Context{root}).isError);
    fs::remove_all(root);
}

TEST(native_files_are_confined_and_protect_code_paths) {
    auto root = makeTempDir("native-files");
    CHECK(!nativeCall(root, "arquivos", "write_file", {{"path", "notas/a.txt"}, {"content", "ola\nmundo ARESTRIX"}}).isError);
    CHECK(nativeCall(root, "arquivos", "read_file", {{"path", "notas/a.txt"}}).content == "ola\nmundo ARESTRIX");
    CHECK(!nativeCall(root, "arquivos", "write_file", {{"path", "notas/a.txt"}, {"content", "!"}, {"append", true}}).isError);
    CHECK(nativeCall(root, "arquivos", "read_file", {{"path", "notas/a.txt"}}).content == "ola\nmundo ARESTRIX!");

    // fuga do projeto
    CHECK(nativeCall(root, "arquivos", "read_file", {{"path", "../fora.txt"}}).isError);
    CHECK(nativeCall(root, "arquivos", "write_file", {{"path", "../fora.txt"}, {"content", "x"}}).isError);
    CHECK(nativeCall(root, "arquivos", "read_file", {{"path", (fs::temp_directory_path() / "qualquer.txt").string()}}).isError);

    // .git ilegivel; pipelines, configuracao e pastas internas nao sao gravaveis (gravar ali injetaria codigo)
    writeFile(root / ".git" / "config", "[remote]\nurl = https://usuario:segredo@exemplo.com/r.git\n");
    CHECK(nativeCall(root, "arquivos", "read_file", {{"path", ".git/config"}}).isError);
    for (const char* path : {"pipelines/main.json", "arestrix.project.json", ".workspace/mcps/x.json", ".git/hooks/pre-commit",
                             ".arestrix/memory.json", ".githooks/pre-commit", "arestrix-mcp-servers.json", "PIPELINES/outro.json"}) {
        auto r = nativeCall(root, "arquivos", "write_file", {{"path", path}, {"content", "x"}});
        CHECK(r.isError);
        CHECK(!fs::exists(root / path));
    }
    CHECK(nativeCall(root, "arquivos", "make_directory", {{"path", "pipelines/novo"}}).isError);
    CHECK(!nativeCall(root, "arquivos", "make_directory", {{"path", "dados/2026"}}).isError && fs::is_directory(root / "dados" / "2026"));

    // listar, informar e buscar
    CHECK(nativeCall(root, "arquivos", "list_directory", {{"path", "notas"}}).content.find("a.txt") != std::string::npos);
    CHECK(nativeCall(root, "arquivos", "list_directory", {{"recursive", true}}).content.find(".git") == std::string::npos);
    CHECK(nativeCall(root, "arquivos", "file_info", {{"path", "notas/a.txt"}}).content.find("\"type\":\"file\"") != std::string::npos);
    CHECK(nativeCall(root, "arquivos", "file_info", {{"path", "nada.txt"}}).content.find("\"exists\":false") != std::string::npos);
    auto found = nativeCall(root, "arquivos", "search_text", {{"query", "arestrix"}});      // sem diferenciar maiusculas
    CHECK(found.content.find("notas/a.txt:2:") != std::string::npos);
    CHECK(nativeCall(root, "arquivos", "search_text", {{"query", "segredo"}}).content == "(nenhum resultado)");   // nao entra em .git
    CHECK(nativeCall(root, "arquivos", "search_text", {{"query", "a"}}).isError);                                 // consulta curta demais

    // binarios e arquivos grandes
    { std::ofstream(root / "bin.dat", std::ios::binary) << std::string("abc\0def", 7); }
    CHECK(nativeCall(root, "arquivos", "read_file", {{"path", "bin.dat"}}).isError);
    CHECK(nativeCall(root, "arquivos", "write_file", {{"path", "grande.txt"}, {"content", std::string(2 * 1024 * 1024 + 1, 'x')}}).isError);

    // as ferramentas write/edit dos AGENTES tambem protegem os caminhos que levam a execucao de codigo
    taskforge::rt::ToolContext tctx;
    tctx.workspaceRoot = root;
    tctx.allowed = {"read", "write", "edit"};
    CHECK(taskforge::rt::executeTool(tctx, "write", {{"path", "pipelines/main.json"}, {"content", "x"}}).isError);
    CHECK(taskforge::rt::executeTool(tctx, "write", {{"path", "arestrix.project.json"}, {"content", "x"}}).isError);
    CHECK(!taskforge::rt::executeTool(tctx, "write", {{"path", "workspace/ok.txt"}, {"content", "x"}}).isError);
    writeFile(root / "pipelines" / "p.json", "abc");
    CHECK(taskforge::rt::executeTool(tctx, "edit", {{"path", "pipelines/p.json"}, {"old_text", "abc"}, {"new_text", "xyz"}}).isError);
    CHECK(taskforge::jsonutil::readFile(root / "pipelines" / "p.json") == "abc");
    fs::remove_all(root);
}

TEST(native_http_requires_project_authorization_and_blocks_internal_targets) {
    namespace nat = taskforge::native;
    auto root = makeTempDir("native-http");
    // sem politica: nada sai, e a mensagem ensina o que fazer
    std::string refusal = nat::http::checkUrl(root, "https://api.exemplo.com/v1");
    CHECK(refusal.find("api.exemplo.com") != std::string::npos && refusal.find("http.json") != std::string::npos);

    writeFile(root / ".workspace" / "native" / "http.json", R"({"allowedHosts":["api.exemplo.com","*.exemplo.org","*","10.0.0.5","localhost"]})");
    CHECK(nat::http::checkUrl(root, "https://api.exemplo.com/v1?q=1").empty());
    CHECK(nat::http::checkUrl(root, "HTTPS://API.EXEMPLO.COM:443/x").empty());
    CHECK(nat::http::checkUrl(root, "https://sub.exemplo.org/x").empty());                    // curinga *.dominio
    CHECK(!nat::http::checkUrl(root, "https://exemplo.org/x").empty());                       // o proprio dominio nao e subdominio
    CHECK(!nat::http::checkUrl(root, "https://outro.com/x").empty());                         // "*" sozinho e ignorado
    CHECK(!nat::http::checkUrl(root, "http://api.exemplo.com/v1").empty());                   // so HTTPS
    CHECK(!nat::http::checkUrl(root, "https://api.exemplo.com:8443/v1").empty());             // so a porta 443
    CHECK(!nat::http::checkUrl(root, std::string("https://usuario") + ":" + "ficticia" + "@api.exemplo.com/").empty());   // credenciais na URL (texto de teste, montado em partes)
    CHECK(!nat::http::checkUrl(root, "https://api.exemplo.com.atacante.com/").empty());       // nao basta "conter" o host
    CHECK(!nat::http::checkUrl(root, "https://api.exemplo.com/a b").empty());

    // destinos locais e privados sao recusados MESMO se alguem os colocar na lista (SSRF)
    for (const char* u : {"https://10.0.0.5/x", "https://localhost/x", "https://127.0.0.1/x", "https://192.168.1.10/x",
                          "https://172.20.0.1/x", "https://169.254.169.254/latest/meta-data", "https://2130706433/x",
                          "https://[::1]/x", "https://servidor.local/x", "https://db.internal/x"}) {
        CHECK(!nat::http::checkUrl(root, u).empty());
    }

    // validacoes que acontecem antes de qualquer rede
    auto call = [&](const json& args) { return nat::call("arestrix.http", "http_get", args, nat::Context{root}); };
    CHECK(call({{"url", "https://api.exemplo.com/"}, {"headers", {{"Authorization", "Bearer abc"}}}}).content.find("bearer_env") != std::string::npos);
    CHECK(call({{"url", "https://api.exemplo.com/"}, {"headers", {{"Cookie", "a=b"}}}}).isError);
    CHECK(call({{"url", "https://api.exemplo.com/"}, {"headers", {{"X-Teste", "a\r\nHost: evil"}}}}).isError);
    CHECK(call({{"url", "https://api.exemplo.com/"}, {"bearer_env", "meu token"}}).isError);       // nao e um nome de variavel
    CHECK(call({{"url", "https://api.exemplo.com/"}, {"bearer_env", "ARX_TEST_TOKEN_NAO_DEFINIDO"}}).content.find("nao esta definida") != std::string::npos);
    fs::remove_all(root);
}

TEST(native_http_policy_is_validated_when_saved_and_tool_filter_accepts_qualified_names) {
    namespace nat = taskforge::native;
    auto root = makeTempDir("native-policy");
    std::string err;
    CHECK(nat::http::readPolicy(root).empty());
    CHECK(nat::http::writePolicy(root, {"API.Exemplo.com", " *.exemplo.org ", "api.exemplo.com", ""}, err) && err.empty());
    auto hosts = nat::http::readPolicy(root);
    CHECK(hosts.size() == 2 && hosts[0] == "api.exemplo.com" && hosts[1] == "*.exemplo.org");
    CHECK(nat::http::checkUrl(root, "https://api.exemplo.com/x").empty() && nat::http::checkUrl(root, "https://v1.exemplo.org/x").empty());
    CHECK(!nat::http::checkUrl(root, "https://outro.com/x").empty());
    for (const char* bad : {"https://a.com", "a.com/caminho", "a.com:443", "localhost", "192.168.0.1", "10.0.0.1", "2130706433", "*.com", "*", "*.*", "a..com", ".a.com", "a b.com", "a_b.com"}) {
        CHECK(!nat::http::writePolicy(root, {bad}, err) && !err.empty());
        err.clear();
    }
    CHECK(nat::http::readPolicy(root).size() == 2);                                    // as recusas nao alteraram o arquivo
    CHECK(nat::http::writePolicy(root, {}, err) && nat::http::readPolicy(root).empty());   // esvaziar fecha o acesso
    CHECK(!nat::http::checkUrl(root, "https://api.exemplo.com/x").empty());
    fs::remove_all(root);

    using TB = taskforge::rt::McpToolbox;
    CHECK(TB::isToolAllowed({}, "arestrix.dados", "json_query"));                        // vazia = todas
    CHECK(TB::isToolAllowed({"json_query"}, "arestrix.dados", "json_query"));            // nome simples (formato antigo)
    CHECK(!TB::isToolAllowed({"json_query"}, "arestrix.dados", "regex_extract"));
    CHECK(TB::isToolAllowed({"arestrix.dados/regex_extract"}, "arestrix.dados", "regex_extract"));
    CHECK(!TB::isToolAllowed({"arestrix.dados/regex_extract"}, "clientes", "regex_extract"));   // outro servidor, mesmo nome
    CHECK(TB::isToolAllowed({"clientes/*"}, "clientes", "qualquer"));
    CHECK(!TB::isToolAllowed({"clientes/*"}, "arestrix.dados", "json_query"));
}

TEST(net_guard_classifies_addresses_and_blocks_dns_rebinding) {
    namespace net = taskforge::rt::net;
    for (const char* ip : {"8.8.8.8", "1.1.1.1", "93.184.216.34", "172.32.0.1", "172.15.255.255", "100.63.0.1", "2606:4700:4700::1111", "2001:4860:4860::8888",
                           "::ffff:8.8.8.8", "64:ff9b::808:808", "2002:808:808::1"})
        CHECK(net::isPublicAddress(ip));
    for (const char* ip : {"127.0.0.1", "127.255.255.254", "0.0.0.0", "10.1.2.3", "172.16.0.1", "172.31.255.255", "192.168.1.1", "169.254.169.254",
                           "100.64.0.1", "100.127.255.255", "224.0.0.1", "255.255.255.255", "240.0.0.1", "192.0.2.1", "198.51.100.7", "203.0.113.9",
                           "198.18.0.1", "::", "::1", "fe80::1", "fc00::1", "fd12:3456::1", "ff02::1", "2001:db8::1", "::ffff:127.0.0.1", "::ffff:10.0.0.1",
                           "::ffff:169.254.169.254", "64:ff9b::7f00:1", "64:ff9b::a00:1", "2002:7f00:1::1", "2002:a9fe:a9fe::1", "2001::1", "100::1", "::127.0.0.1",
                           "nao e um ip", "", "999.1.1.1", "1.2.3"})
        CHECK(!net::isPublicAddress(ip));

    CHECK(net::hostOfUrl("https://API.Exemplo.com/x?y=1") == "api.exemplo.com");
    CHECK(net::hostOfUrl(std::string("https://u") + ":" + "x" + "@api.exemplo.com:443/x") == "api.exemplo.com");
    CHECK(net::hostOfUrl("https://[::1]:443/") == "::1");

    // resolvedor falso: sem rede e sem depender de DNS real
    std::map<std::string, net::Resolution> table;
    table["bom.exemplo.com"].addresses = {"93.184.216.34", "2606:4700:4700::1111"};
    table["interno.exemplo.com"].addresses = {"10.0.0.7"};
    table["misto.exemplo.com"].addresses = {"93.184.216.34", "127.0.0.1"};           // um publico e um interno: recusa
    table["mapeado.exemplo.com"].addresses = {"::ffff:192.168.0.1"};
    table["metadados.exemplo.com"].addresses = {"169.254.169.254"};
    table["vazio.exemplo.com"].error = "o nome 'vazio.exemplo.com' nao foi resolvido";
    net::setResolverForTest([&](const std::string& h) { auto it = table.find(h); return it == table.end() ? net::Resolution{{}, "sem registro"} : it->second; });

    std::vector<std::string> addrs;
    CHECK(net::checkHostIsPublic("bom.exemplo.com", &addrs).empty() && addrs.size() == 2);
    for (const char* h : {"interno.exemplo.com", "misto.exemplo.com", "mapeado.exemplo.com", "metadados.exemplo.com", "vazio.exemplo.com", "desconhecido.exemplo.com"})
        CHECK(!net::checkHostIsPublic(h).empty());
    CHECK(net::checkHostIsPublic("misto.exemplo.com").find("127.0.0.1") != std::string::npos);
    CHECK(net::checkHostIsPublic("8.8.8.8").empty() && !net::checkHostIsPublic("10.0.0.1").empty());   // literal: sem consulta de DNS

    // ponta a ponta nas ferramentas nativas: o host esta AUTORIZADO, mas o DNS aponta para dentro
    auto root = makeTempDir("native-dns");
    std::string err;
    CHECK(taskforge::native::http::writePolicy(root, {"interno.exemplo.com", "misto.exemplo.com", "metadados.exemplo.com"}, err));
    for (const char* h : {"interno.exemplo.com", "misto.exemplo.com", "metadados.exemplo.com"}) {
        auto r = nativeCall(root, "http", "http_get", {{"url", std::string("https://") + h + "/"}});
        CHECK(r.isError && r.content.find("recusad") != std::string::npos);
        auto p = nativeCall(root, "http", "http_post_json", {{"url", std::string("https://") + h + "/"}, {"json", json{{"a", 1}}}});
        CHECK(p.isError && p.content.find("recusad") != std::string::npos);
    }
    net::setResolverForTest(nullptr);
    fs::remove_all(root);

    // o resolvedor do sistema tambem recusa o que e local (funciona sem internet)
    CHECK(!net::checkHostIsPublic("localhost").empty());
}

TEST(native_http_reaches_a_real_public_host_when_online) {
    namespace net = taskforge::rt::net;
    net::setResolverForTest(nullptr);
    std::string e;
    if (!net::checkHostIsPublic("example.com").empty()) { std::cout << "  (sem internet ou DNS: teste ignorado)" << std::endl; return; }
    auto root = makeTempDir("native-online");
    CHECK(taskforge::native::http::writePolicy(root, {"example.com"}, e));
    auto r = nativeCall(root, "http", "http_get", {{"url", "https://example.com/"}});
    if (r.isError && r.content.find("transporte") != std::string::npos) { std::cout << "  (sem conexao: teste ignorado)" << std::endl; fs::remove_all(root); return; }
    CHECK(!r.isError && r.content.find("Example Domain") != std::string::npos);   // a verificacao do endereco conectado nao atrapalha o uso normal
    taskforge::rt::HttpRequest req;
    req.method = "GET";
    req.url = "https://example.com/";
    req.requirePublicPeer = true;
    req.noRedirects = true;
    auto resp = taskforge::rt::httpSend(req);
#ifdef _WIN32
    CHECK(resp.status == 200 && !resp.peer.empty() && net::isPublicAddress(resp.peer));    // o Windows informa o endereco conectado
#else
    CHECK(resp.status == 200);
#endif
    fs::remove_all(root);
}

TEST(native_data_tools_transform_json_csv_regex_and_base64) {
    auto root = makeTempDir("native-data");
    auto q = [&](const json& j, const std::string& path) { return nativeCall(root, "dados", "json_query", {{"json", j}, {"path", path}}); };
    json doc = {{"cliente", {{"nome", "Ana"}, {"enderecos", json::array({{{"cidade", "Recife"}}, {{"cidade", "Olinda"}}})}}}, {"n", 3}};
    CHECK(q(doc, "cliente.nome").content == "Ana");
    CHECK(q(doc, "cliente.enderecos[1].cidade").content == "Olinda");
    CHECK(q(doc, "cliente.enderecos.0.cidade").content == "Recife");
    CHECK(q(doc, "n").content == "3");
    CHECK(q(doc, "cliente.telefone").isError);
    CHECK(q(json(R"({"a":{"b":2}})"), "a.b").content == "2");                      // aceita o JSON como texto

    auto csv = nativeCall(root, "dados", "csv_to_json", {{"csv", "nome,obs\r\nAna,\"disse \"\"oi\"\", depois\nsaiu\"\nBruno,\r\n"}});
    json rows = taskforge::jsonutil::parse(csv.content);
    CHECK(rows.size() == 2 && rows[0]["nome"] == "Ana" && rows[0]["obs"] == "disse \"oi\", depois\nsaiu" && rows[1]["obs"] == "");
    auto back = nativeCall(root, "dados", "json_to_csv", {{"json", rows}});
    json again = taskforge::jsonutil::parse(nativeCall(root, "dados", "csv_to_json", {{"csv", back.content}}).content);
    CHECK(again == rows);                                                           // ida e volta preserva aspas, virgulas e quebras de linha
    CHECK(taskforge::jsonutil::parse(nativeCall(root, "dados", "csv_to_json", {{"csv", "a;b\n1;2"}, {"delimiter", ";"}}).content)[0]["b"] == "2");

    auto rx = [&](const json& args) { return nativeCall(root, "dados", "regex_extract", args); };
    CHECK(rx({{"text", "pedido 123 e 456"}, {"pattern", "\\d+"}}).content == "[\"123\"]");
    CHECK(rx({{"text", "pedido 123 e 456"}, {"pattern", "\\d+"}, {"all", true}}).content == "[\"123\",\"456\"]");
    CHECK(rx({{"text", "id=42;"}, {"pattern", "id=(\\d+)"}, {"group", 1}}).content == "[\"42\"]");
    CHECK(rx({{"text", "x"}, {"pattern", "(["}}).isError);                          // regex invalida: erro claro
    CHECK(rx({{"text", std::string(40, 'a') + "!"}, {"pattern", "(a+)+$"}}).isError);   // backtracking catastrofico: recusado
    CHECK(rx({{"text", "x"}, {"pattern", "(.*)*"}}).isError);
    CHECK(rx({{"text", "abc"}, {"pattern", "a"}, {"group", 5}}).isError);

    for (const std::string text : {std::string(""), std::string("a"), std::string("ab"), std::string("abc"), std::string("Ol\xC3\xA1, mundo!")}) {
        auto enc = nativeCall(root, "dados", "base64_encode", {{"text", text}});
        CHECK(nativeCall(root, "dados", "base64_decode", {{"data", enc.content}}).content == text);
    }
    CHECK(nativeCall(root, "dados", "base64_encode", {{"text", "Man"}}).content == "TWFu");
    CHECK(nativeCall(root, "dados", "base64_decode", {{"data", "@@@"}}).isError);
    fs::remove_all(root);
}

TEST(native_time) {
    auto root = makeTempDir("native-time");

    auto add = [&](const std::string& iso, const json& d) {
        json args = d;
        args["iso"] = iso;
        return taskforge::jsonutil::parse(nativeCall(root, "tempo", "add_duration", args).content)["iso"].str();
    };
    CHECK(add("2024-02-28T10:00:00Z", {{"days", 1}}) == "2024-02-29T10:00:00Z");              // ano bissexto
    CHECK(add("2024-02-28T10:00:00Z", {{"days", 2}}) == "2024-03-01T10:00:00Z");
    CHECK(add("2025-02-28", {{"days", 1}}) == "2025-03-01T00:00:00Z");                        // so data
    CHECK(add("2026-12-31T23:30:00-03:00", {{"minutes", 45}}) == "2027-01-01T00:15:00-03:00");   // mantem o fuso
    CHECK(add("2026-10-13T09:00:00Z", {{"hours", -10}}) == "2026-10-12T23:00:00Z");
    CHECK(nativeCall(root, "tempo", "add_duration", {{"iso", "ontem"}}).isError);
    json d = taskforge::jsonutil::parse(nativeCall(root, "tempo", "diff", {{"from", "2026-10-13T00:00:00Z"}, {"to", "2026-10-15T12:00:00Z"}}).content);
    CHECK(d["seconds"] == 216000 && d["days"].get<double>() == 2.5);
    CHECK(nativeCall(root, "tempo", "add_duration", {{"iso", "2026-10-13"}}).content.find("\"weekday\":\"terca\"") != std::string::npos);
    json now = taskforge::jsonutil::parse(nativeCall(root, "tempo", "now", json::object()).content);
    CHECK(now["iso"].str().size() == 20 && now["iso"].str().back() == 'Z' && now["epoch"].get<int64_t>() > 1700000000);
    json local = taskforge::jsonutil::parse(nativeCall(root, "tempo", "now", {{"timezone", "local"}}).content);
    CHECK(local["epoch"].get<int64_t>() > 1700000000);
    fs::remove_all(root);
}

TEST(native_git_is_read_only_and_rejects_option_injection) {
    if (!taskforge::platform::commandExists("git")) { std::cout << "  (git ausente: teste ignorado)" << std::endl; return; }
    auto root = makeTempDir("native-git");
    auto git = [&](std::vector<std::string> args) {
        taskforge::platform::ProcessSpec spec;
        spec.argv = {"git", "-C", root.string(), "-c", "user.email=t@example.com", "-c", "user.name=Teste", "-c", "commit.gpgsign=false"};
        for (auto& a : args) spec.argv.push_back(a);
        return taskforge::platform::run(spec, 20000).ok();
    };
    CHECK(git({"init", "-q"}));
    writeFile(root / "a.txt", "primeira versao\n");
    CHECK(git({"add", "."}) && git({"commit", "-q", "-m", "inicio"}));
    writeFile(root / "a.txt", "segunda versao\n");

    CHECK(nativeCall(root, "git", "git_status", json::object()).content.find("a.txt") != std::string::npos);
    CHECK(nativeCall(root, "git", "git_log", {{"max_count", 5}}).content.find("inicio") != std::string::npos);
    CHECK(nativeCall(root, "git", "git_diff", {{"path", "a.txt"}}).content.find("+segunda versao") != std::string::npos);
    CHECK(nativeCall(root, "git", "git_show_file", {{"rev", "HEAD"}, {"path", "a.txt"}}).content == "primeira versao\n");

    // injecao de opcao, caminhos invalidos e .git
    CHECK(nativeCall(root, "git", "git_show_file", {{"rev", "--output=pwned.txt"}, {"path", "a.txt"}}).isError);
    CHECK(nativeCall(root, "git", "git_show_file", {{"rev", "-p"}, {"path", "a.txt"}}).isError);
    CHECK(nativeCall(root, "git", "git_show_file", {{"rev", "HEAD"}, {"path", "../fora.txt"}}).isError);
    CHECK(nativeCall(root, "git", "git_show_file", {{"rev", "HEAD"}, {"path", ".git/config"}}).isError);
    CHECK(nativeCall(root, "git", "git_log", {{"path", "../fora"}}).isError);
    CHECK(!fs::exists(root / "pwned.txt"));
    fs::remove_all(root);
}

TEST(native_sqlite_works_and_is_locked_down) {
    auto root = makeTempDir("native-sql");
    auto exec = [&](const std::string& sql, const json& params = json::array(), const std::string& db = "") {
        json a = {{"sql", sql}, {"params", params}};
        if (!db.empty()) a["database"] = db;
        return nativeCall(root, "sqlite", "sql_execute", a);
    };
    auto query = [&](const std::string& sql, const json& params = json::array(), const std::string& db = "") {
        json a = {{"sql", sql}, {"params", params}};
        if (!db.empty()) a["database"] = db;
        return nativeCall(root, "sqlite", "sql_query", a);
    };
    CHECK(query("SELECT 1").isError);                                       // banco ainda nao existe: consulta nao o cria
    CHECK(!fs::exists(root / "data" / "arestrix.db"));
    CHECK(!exec("CREATE TABLE clientes (id INTEGER PRIMARY KEY, nome TEXT NOT NULL, email TEXT, saldo REAL)").isError);
    CHECK(fs::exists(root / "data" / "arestrix.db"));
    auto ins = exec("INSERT INTO clientes (nome, email, saldo) VALUES (?, ?, ?)", {"Ana", "ana@exemplo.com", 10.5});
    CHECK(!ins.isError && taskforge::jsonutil::parse(ins.content)["changes"] == 1 && taskforge::jsonutil::parse(ins.content)["last_insert_rowid"] == 1);
    exec("INSERT INTO clientes (nome, email) VALUES (?, ?)", {"Bruno", nullptr});
    json q = taskforge::jsonutil::parse(query("SELECT id, nome, email, saldo FROM clientes WHERE nome = ?", {"Ana"}).content);
    CHECK(q["row_count"] == 1 && q["rows"][0]["email"] == "ana@exemplo.com" && q["rows"][0]["saldo"].get<double>() == 10.5 && q["rows"][0]["id"] == 1);
    json all = taskforge::jsonutil::parse(query("SELECT nome, email FROM clientes ORDER BY id").content);
    CHECK(all["row_count"] == 2 && all["rows"][1]["email"].is_null());
    CHECK(taskforge::jsonutil::parse(nativeCall(root, "sqlite", "sql_query", {{"sql", "SELECT * FROM clientes"}, {"max_rows", 1}}).content)["truncated"] == true);
    CHECK(nativeCall(root, "sqlite", "list_tables", json::object()).content.find("\"clientes\"") != std::string::npos);
    CHECK(nativeCall(root, "sqlite", "describe_table", {{"table", "clientes"}}).content.find("\"nome\"") != std::string::npos);
    CHECK(nativeCall(root, "sqlite", "describe_table", {{"table", "nao_existe"}}).isError);

    // injecao: o texto vai como parametro, nunca vira SQL
    exec("INSERT INTO clientes (nome) VALUES (?)", {"x'); DROP TABLE clientes; --"});
    CHECK(taskforge::jsonutil::parse(query("SELECT COUNT(*) AS n FROM clientes").content)["rows"][0]["n"] == 3);

    // regras de uso
    CHECK(query("INSERT INTO clientes (nome) VALUES ('a')").isError);                 // consulta nao escreve
    CHECK(query("DELETE FROM clientes").isError);
    CHECK(query("SELECT 1; DROP TABLE clientes").isError);                             // um comando por chamada
    CHECK(exec("SELECT 1; SELECT 2").isError);
    CHECK(query("SELECT * FROM clientes WHERE id = ?", json::array()).isError);        // numero de parametros confere
    CHECK(query("SELECT * FROM nao_existe").isError);
    CHECK(exec("").isError);

    // o que o autorizador recusa: sair do arquivo, mudar configuracao, gatilhos, transacoes
    CHECK(exec("ATTACH DATABASE 'outro.db' AS o").isError);
    CHECK(exec("ATTACH DATABASE '../fora.db' AS o").isError);
    CHECK(exec("PRAGMA writable_schema = ON").isError);
    CHECK(exec("PRAGMA journal_mode = OFF").isError);
    CHECK(query("PRAGMA table_info(clientes)").isError);
    CHECK(exec("CREATE VIRTUAL TABLE v USING fts5(a)").isError);
    CHECK(exec("CREATE TRIGGER t AFTER INSERT ON clientes BEGIN DELETE FROM clientes; END").isError);
    CHECK(exec("BEGIN").isError);
    CHECK(exec("CREATE TEMP TABLE t (a)").isError);
    CHECK(query("SELECT load_extension('x')").isError);
    CHECK(!fs::exists(root / "outro.db") && !fs::exists(root.parent_path() / "fora.db"));
    CHECK(query("SELECT \"clientes\" FROM clientes").isError);                          // aspas duplas nao viram texto (DQS=0)

    // o arquivo: so dentro do projeto, so extensoes de banco, nunca em lugares protegidos
    CHECK(exec("CREATE TABLE t (a)", json::array(), "../fora.db").isError);
    CHECK(exec("CREATE TABLE t (a)", json::array(), "dados.txt").isError);
    CHECK(exec("CREATE TABLE t (a)", json::array(), "pipelines/x.db").isError);
    CHECK(exec("CREATE TABLE t (a)", json::array(), ".git/x.db").isError);
    CHECK(exec("CREATE TABLE t (a)", json::array(), ".workspace/x.db").isError);
    CHECK(!exec("CREATE TABLE t (a)", json::array(), "dados/outro.sqlite").isError);   // outro banco no projeto: permitido
    CHECK(fs::exists(root / "dados" / "outro.sqlite"));

    // limite de tempo: uma consulta que nunca termina e interrompida
    auto t0 = std::chrono::steady_clock::now();
    auto slow = query("WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x+1 FROM c) SELECT count(*) FROM c");
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(slow.isError && secs < 8.0);
    fs::remove_all(root);
}

TEST(native_servers_work_as_mcp_vertices_and_agent_tools_without_any_process) {
    namespace nat = taskforge::native;
    using namespace taskforge::rt;
    taskforge::mcp::McpClient::shutdownSessions();
    auto root = makeTempDir("native-wire");
    fs::path oldCwd = fs::current_path();
    fs::current_path(root);

    // vertice MCP chamando uma ferramenta nativa, com a entrada vinda de um arquivo
    writeFile(root / "entrada.json", R"({"cliente":{"nome":"Ana"}})");
    callMcpTool("n1", "Nome", R"({"server":"arestrix.dados","tool":"json_query",
        "arguments":{"json":"{{input}}","path":"cliente.nome"},"source":{"kind":"file","path":"entrada.json"},"output":{}})");
    CHECK(taskforge::jsonutil::readFile(root / ".arestrix" / "out" / "n1.txt") == "Ana");
    CHECK(taskforge::mcp::McpClient::activeSessions() == 0);                 // nenhum processo foi aberto

    // erro de ferramenta nativa interrompe o pipeline
    bool threw = false;
    try { callMcpTool("n2", "Falha", R"({"server":"arestrix.arquivos","tool":"read_file","arguments":{"path":"../fora"},"source":{"kind":"none"}})"); }
    catch (const std::exception& ex) { threw = std::string(ex.what()).find("falhou") != std::string::npos; }
    CHECK(threw);

    // caixa de ferramentas dos agentes: os nomes seguem mcp__<servidor>__<ferramenta>
    McpToolbox box(root, {"arestrix.tempo", "arestrix.dados"}, {"now", "base64_encode"});
    CHECK(box.definitions().size() == 2);
    CHECK(box.owns("mcp__arestrix_tempo__now") && box.owns("mcp__arestrix_dados__base64_encode") && !box.owns("mcp__arestrix_dados__json_query"));
    CHECK(box.call("mcp__arestrix_dados__base64_encode", {{"text", "Man"}}).content == "TWFu");
    McpToolbox all(root, {"arestrix.arquivos"}, {});
    CHECK(all.definitions().size() == nat::findServer("arestrix.arquivos")->tools.size());
    CHECK(all.definitions()[0].description.find("[Arestrix") == 0);
    CHECK(taskforge::mcp::McpClient::activeSessions() == 0);

    // a lista que a interface mostra: nativos primeiro, e o prefixo e reservado
    json listed = McpToolbox::listProjectServers(root);
    CHECK(listed.size() >= 6 && listed[0]["isNative"] == true && listed[0]["transport"] == "native");
    bool reserved = false;
    try { McpToolbox::loadServerConfig(root, "arestrix.arquivos"); } catch (const std::exception&) { reserved = true; }
    CHECK(reserved);
    bool unknown = false;
    try { McpToolbox bad(root, {"arestrix.nao_existe"}, {}); } catch (const std::exception&) { unknown = true; }
    CHECK(unknown);

    fs::current_path(oldCwd);
    fs::remove_all(root);
}

TEST(native_calls_are_orders_of_magnitude_faster_than_mcp_over_a_process) {
    using taskforge::mcp::McpClient;
    namespace nat = taskforge::native;
    auto root = makeTempDir("native-bench");
    const int nativeCalls = 3000;
    json args = {{"json", R"({"a":{"b":[1,2,3]}})"}, {"path", "a.b[2]"}};
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < nativeCalls; ++i) nat::call("arestrix.dados", "json_query", args, nat::Context{root});
    double nativeUs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / nativeCalls * 1e6;
    std::cout << "  ferramenta nativa: " << nativeUs << " us por chamada" << std::endl;
    CHECK(nativeUs < 500);

    if (taskforge::platform::commandExists("python") || taskforge::platform::commandExists("python3")) {
        McpClient::shutdownSessions();
        auto cfg = countingServer(root / "starts.log");
        McpClient client;
        client.callTool(cfg, "echo", {{"text", "x"}}, 20000);                       // abre a sessao fora da medicao
        const int mcpCalls = 100;
        t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < mcpCalls; ++i) client.callTool(cfg, "echo", {{"text", "x"}}, 20000);
        double mcpUs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / mcpCalls * 1e6;
        McpClient::shutdownSessions();
        std::cout << "  MCP externo (sessao persistente): " << mcpUs << " us por chamada (" << mcpUs / nativeUs << "x mais lento)" << std::endl;
        // A instrumentacao do TSan distorce a razao entre chamada nativa e sessao MCP.
        if (taskforge::platform::getEnv("TSAN_OPTIONS").empty()) {
            CHECK(nativeUs * 10 < mcpUs);
        }
    }
    fs::remove_all(root);
}

TEST(project_archive_exports_project_folder_as_zip) {
    namespace prj = taskforge::project;
    auto root = makeTempDir("project-zip-source");
    auto target = makeTempDir("project-zip-target");
    fs::create_directories(root / "pipelines");
    fs::create_directories(root / ".arestrix");
    fs::create_directories(root / ".git");
    { std::ofstream(root / "arestrix.project.json") << "{\"name\":\"Meu Projeto\"}"; }
    { std::ofstream(root / "pipelines" / "main.json") << "{\"nodes\":[]}"; }
    { std::ofstream(root / ".arestrix" / "secret.txt") << "runtime"; }
    { std::ofstream(root / ".git" / "config") << "git"; }
    { std::ofstream(root / ".env") << "TOKEN=nao-exportar"; }
    { std::ofstream(root / "backup.arestrix.zip") << "zip antigo"; }

    fs::path out;
    std::string error;
    CHECK(prj::ProjectArchive::exportProjectZip(root, target, "Meu Projeto", out, error));
    CHECK(error.empty());
    CHECK(fs::exists(out));
    CHECK(out.filename().string() == "Meu Projeto.arestrix.zip");

    std::ifstream in(out, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    CHECK(bytes.compare(0, 4, "PK\x03\x04") == 0);
    CHECK(bytes.find("Meu Projeto/arestrix.project.json") != std::string::npos);
    CHECK(bytes.find("Meu Projeto/pipelines/main.json") != std::string::npos);
    CHECK(bytes.find(".arestrix/secret.txt") == std::string::npos);
    CHECK(bytes.find(".git/config") == std::string::npos);
    CHECK(bytes.find(".env") == std::string::npos);
    CHECK(bytes.find("backup.arestrix.zip") == std::string::npos);

    fs::path out2;
    CHECK(prj::ProjectArchive::exportProjectZip(root, target, "Meu Projeto", out2, error));
    CHECK(out2 != out);
    CHECK(out2.filename().string() == "Meu Projeto (2).arestrix.zip");

    fs::create_directories(root / "sem-manifesto");
    fs::path invalidOut;
    std::string invalidError;
    CHECK(!prj::ProjectArchive::exportProjectZip(
        root / "sem-manifesto", target, "Sem Manifesto", invalidOut, invalidError));
    CHECK(!invalidError.empty());

    fs::remove_all(root);
    fs::remove_all(target);
}

TEST(open_screen_lists_folders_projects_and_graphs) {
    namespace prj = taskforge::project;
    auto root = makeTempDir("open-list");
    fs::create_directories(root / "zeta-pasta");
    fs::create_directories(root / "Alfa-projeto" / "pipelines");
    { std::ofstream(root / "Alfa-projeto" / "arestrix.project.json") << "{}"; }
    fs::create_directories(root / prj::pathFromUtf8("Programação"));
    fs::create_directories(root / ".oculta");
    { std::ofstream(root / "grafo.json") << "{}"; }
    { std::ofstream(root / "arestrix.project.json") << "{}"; }
    { std::ofstream(root / "legacy.arestrix") << "x"; }
    { std::ofstream(root / "notas.txt") << "x"; }

    auto listing = prj::listOpenableEntries(root);
    CHECK(listing["exists"].get<bool>());
    CHECK(!listing["truncated"].get<bool>());
    CHECK(listing["path"].get<std::string>() == prj::pathToUtf8(root.lexically_normal()));
    CHECK(listing["parent"].get<std::string>() == prj::pathToUtf8(root.lexically_normal().parent_path()));

    // Pastas primeiro, depois arquivos; ocultos e extensoes desconhecidas ficam de fora.
    std::vector<std::string> names, kinds;
    std::string accentedPath;
    for (const auto& e : listing["entries"]) {
        names.push_back(e.value("name", std::string()));
        kinds.push_back(e.value("kind", std::string()));
        CHECK(e.value("modified", int64_t(0)) > 0);
        if (e.value("name", std::string()) == "Programação") accentedPath = e.value("path", std::string());
    }
    CHECK((names == std::vector<std::string>{"Alfa-projeto", "Programação", "zeta-pasta",
                                             "arestrix.project.json", "grafo.json"}));
    CHECK((kinds == std::vector<std::string>{"project", "folder", "folder", "manifest", "json"}));
    CHECK(prj::isProjectDirectory(root / "Alfa-projeto"));
    CHECK(!prj::isProjectDirectory(root / "zeta-pasta"));

    // O caminho com acento volta da interface em UTF-8 e continua navegavel.
    auto inner = prj::listOpenableEntries(prj::pathFromUtf8(accentedPath));
    CHECK(inner["exists"].get<bool>());
    CHECK(inner["entries"].size() == 0);

    // Barra final, pasta inexistente, limite de itens e raiz da unidade.
    auto withSlash = prj::listOpenableEntries(prj::pathFromUtf8(prj::pathToUtf8(root) + "/"));
    CHECK(withSlash["path"].get<std::string>() == listing["path"].get<std::string>());
    auto missing = prj::listOpenableEntries(root / "nao-existe");
    CHECK(!missing["exists"].get<bool>());
    CHECK(missing["entries"].size() == 0);
    auto limited = prj::listOpenableEntries(root, 2);
    CHECK(limited["truncated"].get<bool>());
    CHECK(limited["entries"].size() == 2);
    CHECK(prj::listOpenableEntries(root.root_path())["parent"].get<std::string>().empty());

    fs::remove_all(root);
}

// ---------------------------------------------------------------------------
// Assistente do Studio
// ---------------------------------------------------------------------------
namespace {

struct FakeAssistantHost : taskforge::assistant::AssistantHost {
    json project = json{{"projectId", "p1"}, {"name", "Demo"}, {"rootPath", "C:/demo"}};
    fs::path docs;
    int created = 0, saved = 0, projectUpdates = 0;
    int memoryReviews = 0, memoryDeclares = 0, memoryUnpromotes = 0;
    int memorySearches = 0, memoryRetires = 0;
    std::string lastSearchQuery;
    std::string lastSearchMode;
    std::string lastRetiredPath;
    bool lastReviewAccept = false;
    std::string lastReviewId;
    std::string lastReviewReason;
    json lastStateSpec = json::object();
    std::string lastUnpromoteId;
    std::string lastCreateName;

    json currentProject() override { return project; }
    json recentProjects() override { return json::array(); }
    std::optional<json> createProject(const std::string& name, const std::string&, const std::string&, std::string&) override {
        ++created;
        lastCreateName = name;
        project = json{{"projectId", "p2"}, {"name", name}, {"rootPath", "C:/novo/" + name}};
        return taskforge::assistant::GraphDocument::emptySchema(name, "p2");
    }
    std::optional<json> openProject(const std::string& path, std::string& error) override {
        error = "nao existe: " + path;
        return std::nullopt;
    }
    bool savePipeline(const json&, std::string&) override { ++saved; return true; }
    bool updateProject(const json& patch, json& updated, std::string& error) override {
        if (!patch.is_object()) { error = "patch invalido"; return false; }
        for (const char* key : {"name", "version", "description", "outputDir"}) {
            if (patch.contains(key)) {
                if (!patch.at(key).is_string()) { error = "campo deve ser texto"; return false; }
                project[key] = patch.at(key);
            }
        }
        ++projectUpdates;
        updated = project;
        return true;
    }
    fs::path docsDirectory(taskforge::rt::RuntimeLang) override { return docs; }

    json memoryLevels(const json&, std::string&) override {
        return json{{"project", json{{"projectId", "p1"}, {"lessons", 3},
                                     {"proposals", json::array({json{{"id", "prop-1"}, {"kind", "lesson"}}})},
                                     {"embedding", json{{"state", "ready"}}}}},
                    {"workspace", json{{"configured", true}, {"lessons", 2}}},
                    {"institution", json{{"configured", true}, {"institutionId", "acme"},
                                         {"lessons", 5}}}};
    }
    json memorySearch(const std::string& query, int limit, const std::string& mode,
                      const std::string&, std::string&) override {
        ++memorySearches;
        lastSearchQuery = query;
        lastSearchMode = mode;
        return json{{"ok", true}, {"mode", mode.empty() ? "hybrid" : mode},
                    {"text", "[MEMO:path-1] achado"},
                    {"hits", json::array({json{{"id", "path-1"}, {"kind", "path"}}})},
                    {"limit", limit}};
    }
    bool retireMemoryPath(const std::string& pathId, const std::string&, std::string&) override {
        ++memoryRetires;
        lastRetiredPath = pathId;
        return true;
    }
    bool reviewMemoryProposal(const std::string& id, bool accept, const std::string& reason,
                              std::string&) override {
        ++memoryReviews;
        lastReviewId = id;
        lastReviewAccept = accept;
        lastReviewReason = reason;
        return true;
    }
    bool declareMemoryStateKey(const json& spec, std::string&) override {
        ++memoryDeclares;
        lastStateSpec = spec;
        return true;
    }
    bool unpromoteMemoryPlaybook(const std::string& id, const std::string&, std::string&) override {
        ++memoryUnpromotes;
        lastUnpromoteId = id;
        return true;
    }
};

taskforge::rt::ChatReply scriptedCall(const std::string& id, const std::string& name, json args) {
    taskforge::rt::ChatReply r;
    r.ok = true;
    r.toolCalls.push_back({id, name, std::move(args)});
    return r;
}

taskforge::rt::ChatReply scriptedText(const std::string& text) {
    taskforge::rt::ChatReply r;
    r.ok = true;
    r.text = text;
    return r;
}

} // namespace

TEST(assistant_graph_document_edits_without_losing_fields) {
    namespace as = taskforge::assistant;
    using taskforge::rt::RuntimeLang;
    json schema = as::GraphDocument::emptySchema("g", "p");
    schema["nodes"].push_back(json{{"id", "x"}, {"type", "static"}, {"label", "X"}, {"inputs", json::array()},
                                   {"outputs", json::array()}, {"campoDesconhecido", 42}});
    as::GraphDocument doc(schema);

    auto a = doc.addNode("agent", "Pesquisador", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    auto b = doc.addNode("static", "Relatorio", 600.0, 100.0, "return;", RuntimeLang::Pt);
    CHECK(a.ok && b.ok);
    CHECK(a.uiOp.value("op", std::string()) == "add_node");
    std::string ida = a.result.value("id", std::string()), idb = b.result.value("id", std::string());
    CHECK(doc.node(ida)->at("outputs").size() == 3);   // out + artifact_out + call
    CHECK(doc.node(idb)->value("customLambdaBody", std::string()) == "return;");
    CHECK(!doc.addNode("inexistente", "?", std::nullopt, std::nullopt, "", RuntimeLang::Pt).ok);

    auto c = doc.connect(ida, "", idb, "", RuntimeLang::Pt);
    CHECK(c.ok);
    CHECK(c.uiOp["edge"].value("sourcePortId", std::string()) == ida + "_out_0");
    CHECK(!doc.connect(ida, "", idb, "", RuntimeLang::Pt).ok);                     // duplicada
    CHECK(doc.connect(ida, "artifact_out", idb, "in", RuntimeLang::Pt).ok);        // porta pelo nome
    CHECK(!doc.connect(ida, "nao-existe", idb, "", RuntimeLang::En).ok);
    CHECK(!doc.connect(ida, "", ida, "", RuntimeLang::Pt).ok);

    auto u = doc.updateNode(ida, json{{"label", "Analista"}, {"agentSettings", json{{"inheritModel", false}}}}, RuntimeLang::Pt);
    CHECK(u.ok);
    CHECK(doc.node(ida)->at("agentSettings").value("inheritModel", true) == false);
    CHECK(doc.node(ida)->at("agentSettings").value("inheritSandbox", false) == true);   // mesclado, nao substituido
    CHECK(!doc.updateNode(ida, json{{"type", "static"}}, RuntimeLang::Pt).ok);

    // Ciclo sem decisao e erro; com um condition no meio, e um laco valido.
    auto back = doc.connect(idb, "", ida, "", RuntimeLang::Pt);
    CHECK(back.ok);
    CHECK(!doc.validate(RuntimeLang::Pt).value("ok", true));
    CHECK(doc.disconnect(back.result.value("edgeId", std::string()), RuntimeLang::Pt).ok);
    auto cond = doc.addNode("condition", "Revisar", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    std::string idc = cond.result.value("id", std::string());
    CHECK(doc.connect(idb, "", idc, "", RuntimeLang::Pt).ok);
    CHECK(doc.connect(idc, "branch 0", ida, "", RuntimeLang::Pt).ok);
    json v = doc.validate(RuntimeLang::Pt);
    CHECK(v.value("ok", false));
    CHECK(v.at("warnings").size() >= 1);   // branch 1 sem destino e o vertice X isolado

    auto rm = doc.removeNode(idb, RuntimeLang::Pt);
    CHECK(rm.ok && rm.result.at("removedEdges").size() == 3);
    CHECK(doc.node("x")->value("campoDesconhecido", 0) == 42);
    CHECK(doc.schema().at("edges").size() == 1);
}

TEST(assistant_supports_call_and_interaction_vertices) {
    namespace as = taskforge::assistant;
    using taskforge::rt::RuntimeLang;
    as::GraphDocument doc;

    auto agent = doc.addNode("agent", "Pesquisador", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    auto interaction = doc.addNode("interaction", "Aprovar", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    auto call = doc.addNode("call", "Chamar revisor", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    CHECK(agent.ok && interaction.ok && call.ok);
    std::string agentId = agent.result.value("id", std::string());
    std::string interactionId = interaction.result.value("id", std::string());
    std::string callId = call.result.value("id", std::string());

    // O agente expoe a porta call, como no Graph.buildNode do Studio.
    bool agentCallPort = false;
    auto agentNode = doc.node(agentId);
    CHECK(agentNode.has_value());
    for (const auto& p : agentNode->at("outputs")) {
        if (p.value("name", std::string()) == "call" && p.value("type", std::string()) == "call") agentCallPort = true;
    }
    CHECK(agentCallPort);
    CHECK(doc.node(callId)->at("callSettings").value("input", std::string()) == "");

    // Porta call cria aresta de chamada com os padroes de ICallSettings.
    auto callEdge = doc.connect(agentId, "call", interactionId, "in", RuntimeLang::Pt);
    CHECK(callEdge.ok);
    CHECK(callEdge.result.value("kind", std::string()) == "call");
    CHECK(doc.schema().at("edges").size() == 1);
    CHECK(doc.schema().at("edges")[0].value("kind", std::string()) == "call");
    CHECK(doc.schema().at("edges")[0].at("callSettings").value("maxCalls", 0) == 1);
    CHECK(doc.summary().at("edges")[0].value("kind", std::string()) == "call");

    // O tipo da aresta e coerente com a porta.
    CHECK(!doc.connect(callId, "call", agentId, "in", RuntimeLang::En, "flow").ok);
    CHECK(!doc.connect(interactionId, "", callId, "in", RuntimeLang::En, "call").ok);

    // Vertice Call sem alvo e erro; com um alvo e maxCalls proprio, valida.
    CHECK(!doc.validate(RuntimeLang::Pt).value("ok", true));
    auto c = doc.connect(callId, "call", agentId, "in", RuntimeLang::Pt, "",
                         json{{"maxCalls", 3}, {"description", "revisar"}});
    CHECK(c.ok);
    CHECK(doc.schema().at("edges")[1].at("callSettings").value("maxCalls", 0) == 3);
    CHECK(doc.schema().at("edges")[1].at("callSettings").value("description", std::string()) == "revisar");
    CHECK(doc.validate(RuntimeLang::Pt).value("ok", false));

    // Settings novos editaveis e mesclados, sem perder o restante do objeto.
    auto ui = doc.updateNode(interactionId, json{{"interactionSettings", json{{"channel", "studio"}}}}, RuntimeLang::Pt);
    CHECK(ui.ok);
    CHECK(doc.node(interactionId)->at("interactionSettings").value("channel", std::string()) == "studio");
    CHECK(doc.node(interactionId)->at("interactionSettings").at("form").is_object());
    auto uc = doc.updateNode(callId, json{{"callSettings", json{{"input", "contexto"}}}}, RuntimeLang::Pt);
    CHECK(uc.ok);
    CHECK(doc.node(callId)->at("callSettings").value("input", std::string()) == "contexto");
    CHECK(doc.node(callId)->at("callSettings").at("source").is_object());

    // Alvo de chamada nao pode participar do fluxo.
    CHECK(doc.connect(callId, "", interactionId, "in", RuntimeLang::Pt).ok);
    CHECK(!doc.validate(RuntimeLang::Pt).value("ok", true));
}

TEST(assistant_warns_on_write_conflict_between_parallel_paths) {
    namespace as = taskforge::assistant;
    using taskforge::rt::RuntimeLang;
    as::GraphDocument doc;

    auto a1 = doc.addNode("static", "Coletar", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    auto oa = doc.addNode("output", "Entrega A", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    auto b1 = doc.addNode("static", "Baixar", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    auto ob = doc.addNode("output", "Entrega B", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    CHECK(a1.ok && oa.ok && b1.ok && ob.ok);

    const std::string a1id = a1.result.value("id", std::string());
    const std::string oaid = oa.result.value("id", std::string());
    const std::string b1id = b1.result.value("id", std::string());
    const std::string obid = ob.result.value("id", std::string());

    // Mesmo arquivo escrito de formas diferentes: a comparacao normaliza.
    CHECK(doc.updateNode(oaid, json{{"outputSettings", json{{"destinationPath", "exports\\relatorio.md"}}}},
                         RuntimeLang::Pt).ok);
    CHECK(doc.updateNode(obid, json{{"outputSettings", json{{"destinationPath", "./exports/relatorio.md"}}}},
                         RuntimeLang::Pt).ok);
    CHECK(doc.connect(a1id, "", oaid, "", RuntimeLang::Pt).ok);
    CHECK(doc.connect(b1id, "", obid, "", RuntimeLang::Pt).ok);

    auto hasConflict = [](const json& v) {
        const json& warnings = v.at("warnings");
        for (const auto& w : warnings) {
            if (w.is_string() && w.get<std::string>().find("podem gravar") != std::string::npos) return true;
        }
        return false;
    };

    json v = doc.validate(RuntimeLang::Pt);
    CHECK(v.value("ok", false));   // aviso nunca bloqueia a execucao
    CHECK(hasConflict(v));

    // Com caminho de fluxo entre os dois, um executa depois do outro: deixa de ser corrida.
    CHECK(doc.connect(oaid, "", obid, "", RuntimeLang::Pt).ok);
    CHECK(!hasConflict(doc.validate(RuntimeLang::Pt)));

    // Caminhos diferentes: nada a avisar.
    CHECK(doc.updateNode(obid, json{{"outputSettings", json{{"destinationPath", "exports/outro.md"}}}},
                         RuntimeLang::Pt).ok);
    CHECK(!hasConflict(doc.validate(RuntimeLang::Pt)));
}

TEST(assistant_memory_tools_inspect_and_review) {
    namespace as = taskforge::assistant;
    using taskforge::rt::RuntimeLang;
    json schema = as::GraphDocument::emptySchema("g", "p1");
    schema["nodes"].push_back(json{{"id", "agent-1"}, {"type", "agent"}, {"label", "Agente"},
                                   {"inputs", json::array()}, {"outputs", json::array()},
                                   {"agentSettings", json{{"memory", json{{"mode", "learn"},
                                                                          {"theme", "memoria"}}}}}});
    as::GraphDocument doc(schema);
    FakeAssistantHost host;

    auto inspect = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "memory_inspect",
                                            json{{"level", "all"}});
    CHECK(!inspect.result.isError);
    auto levels = taskforge::jsonutil::parse(inspect.result.content);
    CHECK(levels.value("level", std::string()) == "all");
    CHECK(levels["project"].value("lessons", 0LL) == 3);
    CHECK(levels["workspace"].value("configured", false));
    CHECK(levels["institution"].value("configured", false));
    CHECK(levels["institution"].value("institutionId", std::string()) == "acme");

    auto institution = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "memory_inspect", json{{"level", "institution"}});
    CHECK(!institution.result.isError);
    auto institutionJson = taskforge::jsonutil::parse(institution.result.content);
    CHECK(institutionJson.value("level", std::string()) == "institution");
    CHECK(institutionJson["institution"].value("lessons", 0LL) == 5);

    auto vertex = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "memory_inspect",
                                           json{{"level", "vertex"}, {"node_id", "agent-1"}});
    CHECK(!vertex.result.isError);
    auto vertexJson = taskforge::jsonutil::parse(vertex.result.content);
    CHECK(vertexJson["memory"].value("mode", std::string()) == "learn");

    auto review = as::executeAssistantTool(doc, host, RuntimeLang::Pt,
                                           "memory_review_proposal",
                                           json{{"id", "prop-1"}, {"decision", "accept"},
                                                {"reason", "teste"}});
    CHECK(!review.result.isError);
    CHECK(host.memoryReviews == 1 && host.lastReviewAccept);
    CHECK(host.lastReviewId == "prop-1" && host.lastReviewReason == "teste");

    auto declared = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "memory_declare_state_key",
        json{{"key", "cursor"}, {"scope", "item"},
             {"schema", json{{"type", "object"}}}, {"mode", "versioned"}, {"keep", 2}});
    CHECK(!declared.result.isError);
    CHECK(host.memoryDeclares == 1);
    CHECK(host.lastStateSpec.value("key", std::string()) == "cursor");
    CHECK(host.lastStateSpec.value("scope", std::string()) == "item");
    CHECK(host.lastStateSpec.value("mode", std::string()) == "versioned");

    auto unpromote = as::executeAssistantTool(doc, host, RuntimeLang::Pt,
                                              "memory_unpromote_playbook",
                                              json{{"id", "pb-1"}, {"reason", "teste"}});
    CHECK(!unpromote.result.isError);
    CHECK(host.memoryUnpromotes == 1 && host.lastUnpromoteId == "pb-1");

    auto search = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "memory_search",
                                           json{{"query", "contraste"}, {"mode", "graph"},
                                                {"task_type", "ab"}, {"limit", 4}});
    CHECK(!search.result.isError);
    auto searchJson = taskforge::jsonutil::parse(search.result.content);
    CHECK(searchJson["text"].get<std::string>().find("[MEMO:path-1]") != std::string::npos);
    CHECK(searchJson["hits"].size() == 1);
    CHECK(host.memorySearches == 1 && host.lastSearchQuery == "contraste");
    CHECK(host.lastSearchMode == "graph");

    auto retired = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "memory_retire_path",
                                            json{{"id", "path-1"}, {"reason", "teste"}});
    CHECK(!retired.result.isError);
    CHECK(host.memoryRetires == 1 && host.lastRetiredPath == "path-1");

    CHECK(as::toolRisk("memory_review_proposal") == as::ToolRisk::Confirm);
    CHECK(as::toolRisk("memory_declare_state_key") == as::ToolRisk::Confirm);
    CHECK(as::toolRisk("memory_unpromote_playbook") == as::ToolRisk::Confirm);
    CHECK(as::toolRisk("memory_retire_path") == as::ToolRisk::Confirm);
    CHECK(as::toolRisk("memory_search") == as::ToolRisk::Read);
    CHECK(as::toolRisk("memory_inspect") == as::ToolRisk::Read);
}

TEST(assistant_lists_exports_and_workspace_and_confines_artifact_reads) {
    namespace as = taskforge::assistant;
    using taskforge::rt::RuntimeLang;
    FakeAssistantHost host;
    fs::path root = makeTempDir("assistant-artifacts");
    host.project["rootPath"] = root.string();
    fs::create_directories(root / "exports");
    fs::create_directories(root / "workspace");
    { std::ofstream(root / "exports" / "relatorio.svg") << "<svg/>"; }
    { std::ofstream(root / "workspace" / "resposta.md") << "# Resposta"; }
    { std::ofstream(root.parent_path() / "segredo-artefato.txt") << "segredo"; }

    as::GraphDocument doc;
    auto out = doc.addNode("output", "Entrega", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    CHECK(out.ok);
    std::string outId = out.result.value("id", std::string());
    CHECK(doc.updateNode(outId, json{{"outputSettings", json{{"sourcePath", "workspace/resposta.md"}}}}, RuntimeLang::Pt).ok);

    auto list = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "list_artifacts", json::object());
    CHECK(!list.result.isError);
    CHECK(list.result.content.find("workspace/resposta.md") != std::string::npos);
    CHECK(list.result.content.find("exports/relatorio.svg") != std::string::npos);

    auto read = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "get_artifact", json{{"path", "workspace/resposta.md"}});
    CHECK(!read.result.isError);
    CHECK(read.result.content.find("# Resposta") != std::string::npos);
    auto escape = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "get_artifact",
                                           json{{"path", "../segredo-artefato.txt"}});
    CHECK(escape.result.isError);

    fs::remove_all(root);
}

TEST(assistant_reads_skills_mcp_and_updates_project_metadata) {
    namespace as = taskforge::assistant;
    using taskforge::rt::RuntimeLang;
    FakeAssistantHost host;
    fs::path root = makeTempDir("assistant-assets");
    host.project["rootPath"] = root.string();
    fs::create_directories(root / ".workspace" / "skills" / "revisor");
    json skill = json{{"id", "revisor"}, {"name", "Revisor"}, {"description", "Revisa textos"},
                      {"category", "qa"}, {"license", "MIT"}, {"repoName", "workspace"},
                      {"markdownContent", "# Revisor\n\nRevise o texto."},
                      {"systemPrompt", "Revise."}, {"tools", json::array()}};
    { std::ofstream(root / ".workspace" / "skills" / "revisor" / "skill.json") << skill.dump(2); }
    { std::ofstream(root / ".workspace" / "skills" / "revisor" / "SKILL.md") << "# Revisor\n\nRevise o texto."; }

    as::GraphDocument doc;
    auto agent = doc.addNode("agent", "Escritor", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    std::string agentId = agent.result.value("id", std::string());

    auto list = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "list_skills", json::object());
    CHECK(!list.result.isError);
    CHECK(list.result.content.find("\"revisor\"") != std::string::npos);
    CHECK(list.result.content.find("\"Revisor\"") != std::string::npos);

    auto read = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "get_skill", json{{"id", "revisor"}});
    CHECK(!read.result.isError);
    CHECK(read.result.content.find("Revise o texto.") != std::string::npos);
    CHECK(as::executeAssistantTool(doc, host, RuntimeLang::Pt, "get_skill", json{{"id", "../fora"}}).result.isError);

    auto attached = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "attach_skill",
                                             json{{"node_id", agentId}, {"skill_id", "revisor"}});
    CHECK(!attached.result.isError);
    CHECK(attached.uiOps.size() == 1);
    auto agentNode = doc.node(agentId);
    CHECK(agentNode->at("agentSettings").at("skills").size() == 1);
    CHECK(agentNode->at("agentSettings").value("activeSkillId", std::string()) == "revisor");
    CHECK(as::executeAssistantTool(doc, host, RuntimeLang::Pt, "attach_skill",
                                   json{{"node_id", agentId}, {"skill_id", "revisor"}}).uiOps.size() == 1);
    CHECK(doc.node(agentId)->at("agentSettings").at("skills").size() == 1);   // atualiza, nao duplica

    auto servers = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "list_mcp_servers", json::object());
    CHECK(!servers.result.isError);
    CHECK(servers.result.content.find("arestrix.dados") != std::string::npos);
    auto tools = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "list_mcp_tools", json{{"server", "arestrix.dados"}});
    CHECK(!tools.result.isError);
    CHECK(tools.result.content.find("json_query") != std::string::npos);
    CHECK(as::executeAssistantTool(doc, host, RuntimeLang::Pt, "list_mcp_tools", json{{"server", "nao.existe"}}).result.isError);

    auto updated = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "update_project",
                                            json{{"patch", json{{"name", "Novo Nome"}, {"version", "2.0.0"},
                                                                {"description", "Nova descricao"},
                                                                {"outputDir", "Resultados"}}}});
    CHECK(!updated.result.isError);
    CHECK(host.projectUpdates == 1);
    CHECK(updated.result.content.find("\"Novo Nome\"") != std::string::npos);
    CHECK(updated.result.content.find("\"Resultados\"") != std::string::npos);
    CHECK(doc.schema().at("metadata").value("graphName", std::string()) == "Novo Nome");
    CHECK(doc.schema().at("metadata").value("description", std::string()) == "Nova descricao");
    CHECK(updated.uiOps.size() == 1 && updated.uiOps[0].value("op", std::string()) == "update_project");
    CHECK(updated.uiOps[0].at("patch").value("version", std::string()) == "2.0.0");
    CHECK(updated.uiOps[0].at("patch").value("outputDir", std::string()) == "Resultados");
    CHECK(as::toolRisk("update_project") == as::ToolRisk::Confirm);
    CHECK(as::executeAssistantTool(doc, host, RuntimeLang::Pt, "update_project",
                                   json{{"patch", json{{"name", 42}}}}).result.isError);

    fs::remove_all(root);
}

static void writeLibraryMcpFixture(const fs::path& root) {
    fs::create_directories(root / ".workspace");
    std::ofstream out(root / ".workspace" / "libraries.json", std::ios::binary);
    out << R"json({
  "version": 2,
  "libraries": [
    {"id": "library-arestrix", "name": "Biblioteca Arestrix", "description": "", "kind": "builtin",
     "scope": "studio", "createdAt": "2026-01-01T00:00:00Z", "isBuiltin": true},
    {"id": "lib-test", "name": "Biblioteca de Teste", "description": "", "kind": "local",
     "scope": "workspace", "createdAt": "2026-01-01T00:00:00Z", "isBuiltin": false}
  ],
  "assets": [
    {
      "id": "asset-test-agent",
      "libraryId": "lib-test",
      "kind": "agent-template",
      "name": "test-agent",
      "description": "Agente revisor de testes",
      "category": "Agentes",
      "domain": "Engenharia de Software",
      "subdomain": "Code Review, Debug & Git",
      "version": "1.0.0",
      "license": "MIT",
      "status": "installed",
      "origin": {"repo": "example/repo", "url": "https://example.test", "license": "MIT",
                 "installVersion": "1.0.0", "installHash": "hash-test"},
      "provenance": {"sourceKind": "workspace", "sourceId": "lib-test", "importedAt": "2026-01-01T00:00:00Z"},
      "audit": {"verdict": "APPROVE", "riskScore": 0, "policyVersion": "test", "hash": "hash-test",
                "findings": [], "warnings": []},
      "payload": {"kind": "agent-template", "template": {
        "id": "tpl-test", "name": "test-agent", "taskType": "agent", "description": "",
        "inputs": [{"name": "in", "type": "flow"}],
        "outputs": [{"name": "out", "type": "flow"}],
        "parameters": {"tone": {"label": "Tom", "type": "string", "defaultValue": "formal", "description": ""}},
        "lambdaBodyTemplate": "",
        "agentSettings": {"inheritSandbox": true, "inheritModel": false,
                          "model": {"provider": "local", "model": "demo"},
                          "skills": [], "activeSkillId": ""}
      }},
      "createdAt": "2026-01-01T00:00:00Z",
      "updatedAt": "2026-01-01T00:00:00Z"
    },
    {
      "id": "asset-test-skill",
      "libraryId": "lib-test",
      "kind": "skill",
      "name": "revisor-testes",
      "description": "Revisa testes automatizados",
      "category": "Skills",
      "version": "1.0.0",
      "license": "MIT",
      "status": "available",
      "provenance": {"sourceKind": "workspace", "sourceId": "lib-test", "importedAt": "2026-01-01T00:00:00Z"},
      "audit": {"verdict": "APPROVE", "riskScore": 0, "policyVersion": "test", "hash": "hash-skill",
                "findings": [], "warnings": []},
      "payload": {"kind": "skill", "markdownContent": "---\nname: revisor-testes\n---\n# Revisor de testes",
                  "systemPrompt": "Revise os testes.", "tools": ["read"]},
      "createdAt": "2026-01-01T00:00:00Z",
      "updatedAt": "2026-01-01T00:00:00Z"
    },
    {
      "id": "asset-test-mcp",
      "libraryId": "lib-test",
      "kind": "mcp",
      "name": "eco-test",
      "description": "Servidor MCP de teste",
      "category": "MCPs",
      "version": "1.0.0",
      "license": "MIT",
      "status": "available",
      "provenance": {"sourceKind": "workspace", "sourceId": "lib-test", "importedAt": "2026-01-01T00:00:00Z"},
      "audit": {"verdict": "APPROVE", "riskScore": 0, "policyVersion": "test", "hash": "hash-mcp",
                "findings": [], "warnings": []},
      "payload": {"kind": "mcp", "transport": "stdio", "command": "node", "args": ["server.js"],
                  "env": {"TOKEN": "${TOKEN}"},
                  "cachedTools": [{"name": "echo", "description": "Echo"}]},
      "createdAt": "2026-01-01T00:00:00Z",
      "updatedAt": "2026-01-01T00:00:00Z"
    }
  ],
  "updatedAt": "2026-01-01T00:00:00Z"
})json";
}

TEST(library_catalog_write_operations) {
    namespace lib = taskforge::libraries;
    fs::path root = makeTempDir("library-catalog");
    writeLibraryMcpFixture(root);

    lib::LibraryCatalog catalog;
    std::string warning;
    CHECK(lib::LibraryCatalog::load(root, catalog, warning));
    CHECK(catalog.find("asset-test-agent") != nullptr);
    CHECK(catalog.find("asset-test-mcp") != nullptr);

    std::string error;
    auto installed = catalog.installAsset("asset-test-skill", true, error);
    CHECK(installed.value("ok", false));
    CHECK(fs::is_regular_file(root / ".workspace" / "skills" / "asset-test-skill" / "SKILL.md"));
    CHECK(fs::is_regular_file(root / ".workspace" / "skills" / "asset-test-skill" / "skill.json"));
    CHECK(catalog.find("asset-test-skill")->value("status", std::string()) == "installed");

    auto mcpInstalled = catalog.installAsset("asset-test-mcp", true, error);
    CHECK(mcpInstalled.value("ok", false));
    CHECK(fs::is_regular_file(root / ".workspace" / "mcps" / "asset-test-mcp.json"));
    CHECK(lib::LibraryCatalog::load(root, catalog, warning));
    CHECK(catalog.find("asset-test-skill")->value("status", std::string()) == "installed");

    auto derived = catalog.deriveAsset("asset-test-agent", "Meu Revisor", "", error);
    CHECK(derived.value("ok", false));
    const std::string derivedId = derived.value("asset_id", std::string());
    CHECK(!derivedId.empty());
    const json* derivedAsset = catalog.find(derivedId);
    CHECK(derivedAsset != nullptr);
    CHECK(derivedAsset->at("derivedFrom").value("assetId", std::string()) == "asset-test-agent");
    const std::string ownLibrary = derivedAsset->value("libraryId", std::string());
    CHECK(catalog.findLibrary(ownLibrary) != nullptr);
    CHECK(catalog.findLibrary(ownLibrary)->value("name", std::string()) == "Minha biblioteca");

    auto audited = catalog.auditAsset("asset-test-agent", error);
    CHECK(audited.value("ok", false));
    CHECK(audited.at("audit").value("verdict", std::string()) == "APPROVE");
    CHECK(!audited.at("audit").value("hash", std::string()).empty());

    const std::string bundledId = "asset-library-arestrix-agent-resolve-pr-feedback";
    auto bundledAudit = catalog.auditAsset(bundledId, error);
    CHECK(bundledAudit.value("ok", false));
    const std::string bundledHash = bundledAudit.at("audit").value("hash", std::string());
    CHECK(!bundledHash.empty());

    auto restored = catalog.restoreAsset(bundledId, error);
    CHECK(restored.value("ok", false));

    lib::LibraryCatalog reloaded;
    CHECK(lib::LibraryCatalog::load(root, reloaded, warning));
    CHECK(reloaded.find(derivedId) != nullptr);
    CHECK(reloaded.find("asset-test-skill")->value("status", std::string()) == "installed");
    CHECK(reloaded.find("asset-test-mcp")->value("status", std::string()) == "installed");
    // A restauracao volta ao hash de fabrica, nao ao hash da reauditoria.
    CHECK(reloaded.find(bundledId) != nullptr);
    CHECK(reloaded.find(bundledId)->at("audit").value("hash", std::string()) != bundledHash);

    fs::remove_all(root);
}

TEST(library_mcp_server_protocol) {
    fs::path root = makeTempDir("library-mcp-server");
    writeLibraryMcpFixture(root);

    std::ostringstream script;
    script << R"json({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05"}})json" << '\n';
    script << R"json({"jsonrpc":"2.0","method":"notifications/initialized"})json" << '\n';
    script << R"json({"jsonrpc":"2.0","id":2,"method":"tools/list"})json" << '\n';
    script << R"json({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"library_search_assets","arguments":{"query":"revisor"}}})json" << '\n';
    script << R"json({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"library_get_asset","arguments":{"id":"asset-test-agent"}}})json" << '\n';
    script << R"json({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"library_audit_asset","arguments":{"asset_id":"asset-test-agent"}}})json" << '\n';
    script << R"json({"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"library_get_asset","arguments":{"id":"nao-existe"}}})json" << '\n';
    std::istringstream input(script.str());

    std::ostringstream output;
    CHECK(taskforge::libraries::runLibraryMcpServer(input, output, root) == 0);

    std::istringstream lines(output.str());
    std::vector<json> responses;
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty()) responses.push_back(taskforge::jsonutil::parse(line));
    }
    CHECK(responses.size() == 6);
    CHECK(responses[0].at("result").value("protocolVersion", std::string()) == "2024-11-05");
    CHECK(responses[0].at("result").at("serverInfo").value("name", std::string()) == "arestrix-mcp-biblioteca");
    CHECK(responses[1].at("result").at("tools").size() == 7);
    CHECK(responses[2].at("result").at("content")[0].value("text", std::string()).find("asset-test-agent") != std::string::npos);
    CHECK(responses[3].at("result").at("content")[0].value("text", std::string()).find("tpl-test") != std::string::npos);
    CHECK(responses[4].at("result").at("content")[0].value("text", std::string()).find("APPROVE") != std::string::npos);
    CHECK(responses[5].at("result").value("isError", false));

    fs::remove_all(root);
}

TEST(native_library_server_reads_and_audits) {
    namespace lib = taskforge::libraries;
    namespace nat = taskforge::native;
    fs::path root = makeTempDir("native-library");
    writeLibraryMcpFixture(root);

    CHECK(nat::isNativeServer("arestrix.biblioteca"));
    const nat::Server* server = nat::findServer("arestrix.biblioteca");
    CHECK(server != nullptr);
    CHECK(server->tools.size() == 7);

    nat::Context ctx{root, taskforge::rt::RuntimeLang::Pt};
    auto list = nat::call("arestrix.biblioteca", "library_list_assets", json{{"library", "lib-test"}}, ctx);
    CHECK(!list.isError);
    CHECK(list.content.find("asset-test-agent") != std::string::npos);
    CHECK(list.content.find("Biblioteca de Teste") != std::string::npos);

    auto get = nat::call("arestrix.biblioteca", "library_get_asset", json{{"id", "asset-test-agent"}}, ctx);
    CHECK(!get.isError);
    CHECK(get.content.find("tpl-test") != std::string::npos);

    auto audit = nat::call("arestrix.biblioteca", "library_audit_asset",
                           json{{"asset_id", "asset-test-agent"}}, ctx);
    CHECK(!audit.isError);
    CHECK(audit.content.find("APPROVE") != std::string::npos);

    auto missing = nat::call("arestrix.biblioteca", "library_get_asset", json{{"id", "nao-existe"}}, ctx);
    CHECK(missing.isError);

    fs::remove_all(root);
}

TEST(library_mcp_server_scales_with_large_catalog) {
    fs::path root = makeTempDir("library-mcp-stress");
    fs::create_directories(root / ".workspace");
    constexpr int kAssets = 2000;
    {
        json state = json::object();
        state["version"] = 2;
        state["libraries"] = json::array({
            json{{"id", "library-arestrix"}, {"name", "Biblioteca Arestrix"}, {"description", ""},
                 {"kind", "builtin"}, {"scope", "studio"}, {"createdAt", "2026-01-01T00:00:00Z"},
                 {"isBuiltin", true}},
            json{{"id", "lib-stress"}, {"name", "Biblioteca de Estresse"}, {"description", ""},
                 {"kind", "local"}, {"scope", "workspace"}, {"createdAt", "2026-01-01T00:00:00Z"},
                 {"isBuiltin", false}}
        });
        json assets = json::array();
        for (int i = 0; i < kAssets; ++i) {
            const std::string suffix = std::to_string(i);
            assets.push_back(json{
                {"id", "asset-stress-" + suffix},
                {"libraryId", "lib-stress"},
                {"kind", "mcp"},
                {"name", "stress-" + suffix},
                {"description", "Servidor MCP de estresse numero " + suffix},
                {"category", "MCPs"},
                {"domain", "Stress"},
                {"subdomain", "Carga"},
                {"version", "1.0.0"},
                {"license", "MIT"},
                {"status", "available"},
                {"provenance", json{{"sourceKind", "workspace"}, {"sourceId", "lib-stress"},
                                    {"importedAt", "2026-01-01T00:00:00Z"}}},
                {"audit", json{{"verdict", "APPROVE"}, {"riskScore", 0}, {"policyVersion", "test"},
                               {"hash", "hash-" + suffix}, {"findings", json::array()},
                               {"warnings", json::array()}}},
                {"payload", json{{"kind", "mcp"}, {"transport", "stdio"}, {"command", "node"},
                                 {"args", json::array({"server.js"})},
                                 {"cachedTools", json::array({json{{"name", "echo"}, {"description", "Echo"}}})}}},
                {"createdAt", "2026-01-01T00:00:00Z"},
                {"updatedAt", "2026-01-01T00:00:00Z"}
            });
        }
        state["assets"] = assets;
        state["updatedAt"] = "2026-01-01T00:00:00Z";
        std::ofstream out(root / ".workspace" / "libraries.json", std::ios::binary);
        out << state.dump();
    }

    constexpr int kCalls = 1000;
    std::ostringstream script;
    script << R"json({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05"}})json" << '\n';
    for (int i = 0; i < kCalls; ++i) {
        script << R"json({"jsonrpc":"2.0","id":)json" << (100 + i)
               << R"json(,"method":"tools/call","params":{"name":"library_search_assets","arguments":{"query":"stress-42"}}})json"
               << '\n';
    }

    const auto started = std::chrono::steady_clock::now();
    std::istringstream input(script.str());
    std::ostringstream output;
    CHECK(taskforge::libraries::runLibraryMcpServer(input, output, root) == 0);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - started).count();
    const double opsPerSecond = elapsed > 0 ? (kCalls * 1000.0 / static_cast<double>(elapsed)) : 0.0;
    std::cout << "[benchmark] biblioteca MCP: " << kAssets << " assets, " << kCalls
              << " buscas em " << elapsed << " ms (" << opsPerSecond << " ops/s)\n";
    CHECK(elapsed < 10000);   // margem folgada; o numero real aparece no log

    fs::remove_all(root);
}

TEST(assistant_library_tools_list_get_and_add_node) {
    namespace as = taskforge::assistant;
    using taskforge::rt::RuntimeLang;
    FakeAssistantHost host;
    fs::path root = makeTempDir("assistant-library");
    host.project["rootPath"] = root.string();
    fs::create_directories(root / ".workspace");
    {
        std::ofstream out(root / ".workspace" / "libraries.json", std::ios::binary);
        out << R"json({
  "version": 2,
  "libraries": [
    {"id": "library-arestrix", "name": "Biblioteca Arestrix", "description": "", "kind": "builtin",
     "scope": "studio", "createdAt": "2026-01-01T00:00:00Z", "isBuiltin": true},
    {"id": "lib-test", "name": "Biblioteca de Teste", "description": "", "kind": "local",
     "scope": "workspace", "createdAt": "2026-01-01T00:00:00Z", "isBuiltin": false}
  ],
  "assets": [
    {
      "id": "asset-test-agent",
      "libraryId": "lib-test",
      "kind": "agent-template",
      "name": "test-agent",
      "description": "Agente revisor de testes",
      "category": "Agentes",
      "domain": "Engenharia de Software",
      "subdomain": "Code Review, Debug & Git",
      "version": "1.0.0",
      "license": "MIT",
      "status": "installed",
      "origin": {"repo": "example/repo", "url": "https://example.test", "license": "MIT",
                 "installVersion": "1.0.0", "installHash": "hash-test"},
      "provenance": {"sourceKind": "workspace", "sourceId": "lib-test", "importedAt": "2026-01-01T00:00:00Z"},
      "audit": {"verdict": "APPROVE", "riskScore": 0, "policyVersion": "test", "hash": "hash-test",
                "findings": [], "warnings": []},
      "payload": {"kind": "agent-template", "template": {
        "id": "tpl-test", "name": "test-agent", "taskType": "agent", "description": "",
        "inputs": [{"name": "in", "type": "flow"}],
        "outputs": [{"name": "out", "type": "flow"}],
        "parameters": {"tone": {"label": "Tom", "type": "string", "defaultValue": "formal", "description": ""}},
        "lambdaBodyTemplate": "",
        "agentSettings": {"inheritSandbox": true, "inheritModel": false,
                          "model": {"provider": "local", "model": "demo"},
                          "skills": [], "activeSkillId": ""}
      }},
      "createdAt": "2026-01-01T00:00:00Z",
      "updatedAt": "2026-01-01T00:00:00Z"
    },
    {
      "id": "asset-test-skill",
      "libraryId": "lib-test",
      "kind": "skill",
      "name": "revisor-testes",
      "description": "Revisa testes automatizados",
      "category": "Skills",
      "version": "1.0.0",
      "license": "MIT",
      "status": "available",
      "provenance": {"sourceKind": "workspace", "sourceId": "lib-test", "importedAt": "2026-01-01T00:00:00Z"},
      "audit": {"verdict": "APPROVE", "riskScore": 0, "policyVersion": "test", "hash": "hash-skill",
                "findings": [], "warnings": []},
      "payload": {"kind": "skill", "markdownContent": "# Revisor de testes",
                  "systemPrompt": "Revise os testes.", "tools": ["read"]},
      "createdAt": "2026-01-01T00:00:00Z",
      "updatedAt": "2026-01-01T00:00:00Z"
    }
  ],
  "updatedAt": "2026-01-01T00:00:00Z"
})json";
    }

    as::GraphDocument doc(as::GraphDocument::emptySchema("g", "p1"));

    auto list = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "library_list_assets",
                                         json{{"library", "lib-test"}});
    CHECK(!list.result.isError);
    CHECK(list.result.content.find("asset-test-agent") != std::string::npos);
    CHECK(list.result.content.find("test-agent") != std::string::npos);
    CHECK(list.result.content.find("Biblioteca de Teste") != std::string::npos);

    auto builtin = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_list_assets",
        json{{"library", "library-arestrix"}, {"limit", 5}});
    CHECK(!builtin.result.isError);
    auto builtinJson = taskforge::jsonutil::parse(builtin.result.content);
    CHECK(builtinJson.value("total", 0) >= 300);
    CHECK(builtinJson["assets"].size() == 5);
    CHECK(builtinJson["assets"][0].value("kind", std::string()) == "agent-template");
    CHECK(builtinJson["assets"][0].value("libraryName", std::string()) == "Biblioteca Arestrix");

    auto filtered = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_list_assets",
        json{{"library", "lib-test"}, {"domain", "Engenharia"}});
    CHECK(!filtered.result.isError);
    CHECK(filtered.result.content.find("asset-test-agent") != std::string::npos);
    CHECK(filtered.result.content.find("asset-test-skill") == std::string::npos);

    auto search = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_search_assets", json{{"query", "revisor"}});
    CHECK(!search.result.isError);
    CHECK(search.result.content.find("asset-test-agent") != std::string::npos);
    CHECK(search.result.content.find("asset-test-skill") != std::string::npos);

    auto got = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_get_asset", json{{"id", "asset-test-agent"}});
    CHECK(!got.result.isError);
    CHECK(got.result.content.find("tpl-test") != std::string::npos);
    CHECK(got.result.content.find("hash-test") != std::string::npos);

    auto add = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_add_node",
        json{{"asset_id", "asset-test-agent"}, {"label", "Revisor"}, {"x", 120}, {"y", 80}});
    CHECK(!add.result.isError);
    auto added = taskforge::jsonutil::parse(add.result.content);
    const std::string nodeId = added.value("node_id", std::string());
    CHECK(!nodeId.empty());
    auto node = doc.node(nodeId);
    CHECK(node.has_value());
    CHECK(node->value("type", std::string()) == "agent");
    CHECK(node->value("label", std::string()) == "Revisor");
    CHECK(node->at("position").value("x", 0.0) == 120.0);
    CHECK(node->value("presetId", std::string()) == "tpl-test");
    CHECK(node->at("agentSettings").value("inheritModel", true) == false);
    CHECK(node->at("parameters").value("tone", std::string()) == "formal");
    CHECK(node->at("librarySource").value("assetId", std::string()) == "asset-test-agent");
    CHECK(add.uiOps.size() == 1);
    CHECK(add.uiOps[0].value("op", std::string()) == "add_node");

    auto skillNode = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_add_node", json{{"asset_id", "asset-test-skill"}});
    CHECK(!skillNode.result.isError);
    auto skillAdded = taskforge::jsonutil::parse(skillNode.result.content);
    auto skillVertex = doc.node(skillAdded.value("node_id", std::string()));
    CHECK(skillVertex.has_value());
    CHECK(skillVertex->value("type", std::string()) == "agent");
    CHECK(skillVertex->at("agentSettings").value("activeSkillId", std::string()) == "asset-test-skill");
    CHECK(skillVertex->at("agentSettings").at("skills").size() == 1);

    auto missing = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_add_node", json{{"asset_id", "nao-existe"}});
    CHECK(missing.result.isError);

    fs::remove_all(root);
}

TEST(assistant_copilot_mcp_library_env_and_standalone_compile) {
    namespace as = taskforge::assistant;
    using taskforge::rt::RuntimeLang;

    struct CopilotTestHost : FakeAssistantHost {
        std::map<std::string, std::string> appliedEnv;
        bool compileCalled = false;
        bool lastExportStandalone = false;
        json lastRunnerPatch = json::object();

        bool setNonSecretEnv(const std::string& key, const std::string& value, std::string& error) override {
            (void)error;
            appliedEnv[key] = value;
            return true;
        }
        json compileProject(const json& schema, bool exportStandalone, const json& runnerPatch,
                            std::string& error) override {
            (void)schema;
            (void)error;
            compileCalled = true;
            lastExportStandalone = exportStandalone;
            lastRunnerPatch = runnerPatch;
            return json{
                {"ok", true},
                {"mode", exportStandalone ? "standalone" : "check"},
                {"executablePath", "dist/runner/demo.exe"},
                {"manifestPath", "dist/runner/runner_manifest.json"}
            };
        }
    };

    CopilotTestHost host;
    fs::path root = makeTempDir("assistant-copilot-mcp");
    host.project["rootPath"] = root.string();
    as::GraphDocument doc(json{{"nodes", json::array()}, {"edges", json::array()}});

    // 1. Taxonomia em 2 niveis sobre os 500 MCPs embutidos
    auto tax = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "library_taxonomy", json{{"kind", "mcp"}});
    CHECK(!tax.result.isError);
    auto taxJson = taskforge::jsonutil::parse(tax.result.content);
    CHECK(taxJson.value("total", 0) >= 500);
    CHECK(taxJson["domains"].is_object());

    // 2. Busca multi-token com filtro de transporte / zero_auth
    auto search = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_search_assets",
        json{{"query", "github"}, {"kind", "mcp"}, {"limit", 5}});
    CHECK(!search.result.isError);
    auto searchJson = taskforge::jsonutil::parse(search.result.content);
    CHECK(searchJson["assets"].size() >= 1);
    const std::string mcpAssetId = searchJson["assets"][0].value("id", std::string());
    CHECK(!mcpAssetId.empty());

    // 3. Detalhe compacto com requiredEnvVars e cachedTools
    auto detail = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "library_get_asset", json{{"id", mcpAssetId}});
    CHECK(!detail.result.isError);
    auto detailJson = taskforge::jsonutil::parse(detail.result.content);
    CHECK(detailJson.contains("requiredEnvVars"));
    CHECK(detailJson.contains("envStatus"));

    // 4. Imutabilidade da Biblioteca Arestrix: agente local NAO pode editar ativo em library-arestrix
    auto forbiddenEdit = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_edit_asset",
        json{{"asset_id", mcpAssetId}, {"patch", json{{"name", "Hacked Builtin"}}}});
    CHECK(forbiddenEdit.result.isError);

    // 4b. Fluxo correto: copia para "Minha biblioteca", edita a copia e insere no grafo
    auto derivedMcp = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_derive_asset",
        json{{"asset_id", mcpAssetId}, {"name", "Meu GitHub MCP"}});
    CHECK(!derivedMcp.result.isError);
    auto derivedMcpJson = taskforge::jsonutil::parse(derivedMcp.result.content);
    const std::string copyAssetId = derivedMcpJson.value("asset_id", std::string());
    CHECK(!copyAssetId.empty());
    CHECK(copyAssetId != mcpAssetId);
    CHECK(copyAssetId.size() <= 64);

    auto editedCopy = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_edit_asset",
        json{{"asset_id", copyAssetId}, {"patch", json{{"description", "Copia customizada pelo agente local"}}}});
    CHECK(!editedCopy.result.isError);

    // 4c. 1-step library_add_node em ativo MCP da Biblioteca Arestrix: copia/reaproveita copia em Minha biblioteca,
    // instala em .workspace/mcps, grava mcp-ledger e cria vertice type=mcp sem jamais alterar library-arestrix.
    auto addedMcp = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "library_add_node",
        json{{"asset_id", mcpAssetId}, {"label", "GitHub MCP"}, {"tool", "list_issues"}});
    CHECK(!addedMcp.result.isError);
    auto addedMcpJson = taskforge::jsonutil::parse(addedMcp.result.content);
    CHECK(addedMcpJson.value("type", std::string()) == "mcp");
    CHECK(addedMcpJson.value("installed", false) == true);
    CHECK(addedMcpJson.value("server", std::string()) == copyAssetId);
    CHECK(addedMcpJson.value("source_asset_id", std::string()) == mcpAssetId);
    CHECK(addedMcpJson.value("tool", std::string()) == "list_issues");
    CHECK(fs::is_regular_file(root / ".workspace" / "mcps" / (copyAssetId + ".json")));
    CHECK(fs::is_regular_file(root / ".workspace" / "governance" / "mcp-ledger.json"));
    // Original em library-arestrix permanece intacto (status=available, nao alterado)
    auto originalAfter = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "library_get_asset", json{{"id", mcpAssetId}});
    CHECK(!originalAfter.result.isError);
    auto originalAfterJson = taskforge::jsonutil::parse(originalAfter.result.content);
    CHECK(originalAfterJson.value("libraryId", std::string()) == "library-arestrix");
    CHECK(originalAfterJson.value("status", std::string()) == "available");

    // 5. validate_graph passa sem erros de governanca MCP
    auto val = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "validate_graph", json::object());
    CHECK(!val.result.isError);
    auto valJson = taskforge::jsonutil::parse(val.result.content);
    CHECK(valJson.value("ok", false) == true);

    // 6. check_environment retorna status booleano e toolchain sem expor segredos
    auto envCheck = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "check_environment",
        json{{"vars", json::array({"ARESTRIX_TEST_NONEXISTENT_VAR"})}});
    CHECK(!envCheck.result.isError);
    auto envJson = taskforge::jsonutil::parse(envCheck.result.content);
    CHECK(envJson.value("installedMcpCount", 0) >= 1);
    CHECK(envJson["toolchain"].is_object());

    // 7. configure_environment aplica nao-segredos e bloqueia segredos em texto claro
    auto cfgEnv = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "configure_environment",
        json{
            {"set_non_secret", json{{"AWS_REGION", "us-east-1"}, {"GITHUB_PERSONAL_ACCESS_TOKEN", "ghp_blocked"}}},
            {"request_user_secrets", json::array({"GITHUB_PERSONAL_ACCESS_TOKEN"})}
        });
    CHECK(!cfgEnv.result.isError);
    auto cfgJson = taskforge::jsonutil::parse(cfgEnv.result.content);
    CHECK(host.appliedEnv["AWS_REGION"] == "us-east-1");
    CHECK(host.appliedEnv.count("GITHUB_PERSONAL_ACCESS_TOKEN") == 0);
    CHECK(cfgJson["blockedSecrets"].size() == 1);
    CHECK(cfgJson["requestedUserSecrets"].size() == 1);

    // 8. compile_project valida, salva e invoca exportacao standalone
    auto comp = as::executeAssistantTool(
        doc, host, RuntimeLang::Pt, "compile_project",
        json{{"mode", "standalone"}, {"output_name", "demo"}, {"title", "Demo App"}});
    CHECK(!comp.result.isError);
    CHECK(host.compileCalled == true);
    CHECK(host.lastExportStandalone == true);
    CHECK(host.lastRunnerPatch.value("outputName", std::string()) == "demo");
    CHECK(as::toolRisk("compile_project") == as::ToolRisk::Confirm);
    CHECK(as::toolRisk("configure_environment") == as::ToolRisk::Confirm);
    CHECK(as::toolRisk("library_taxonomy") == as::ToolRisk::Read);
    CHECK(as::toolRisk("library_install_asset") == as::ToolRisk::Edit);

    fs::remove_all(root);
}

TEST(assistant_attaches_only_audited_mcp_servers) {
    namespace as = taskforge::assistant;
    using taskforge::rt::RuntimeLang;
    FakeAssistantHost host;
    fs::path root = makeTempDir("assistant-mcp");
    host.project["rootPath"] = root.string();
    fs::create_directories(root / ".workspace" / "mcps");
    fs::create_directories(root / ".workspace" / "governance");

    auto writeServer = [&](const std::string& id, bool enabled) {
        json cfg = json{{"id", id}, {"name", id}, {"transport", "stdio"}, {"command", "node"},
                        {"args", json::array({"server.js"})}, {"isEnabled", enabled},
                        {"cachedTools", json::array({json{{"name", "echo"}, {"description", "Echo"},
                                                          {"inputSchema", json{{"type", "object"}}}}})}};
        std::ofstream(root / ".workspace" / "mcps" / (id + ".json")) << cfg.dump(2);
    };
    writeServer("eco", true);
    writeServer("pendente", true);
    writeServer("rogue", true);

    auto ledgerEntry = [](const std::string& id, const std::string& verdict, const std::string& hash) {
        return json{{"hash", hash}, {"serverId", id}, {"name", id}, {"transport", "stdio"}, {"verdict", verdict},
                    {"riskScore", verdict == "REJECT" ? 95 : 0}, {"auditedAt", "2026-10-27T00:00:00Z"},
                    {"auditedBy", "test"}, {"findingsCount", 0}, {"findings", json::array()},
                    {"warnings", json::array()}, {"checklist", json::array()}, {"toolCount", 1},
                    {"toolNames", json::array({"echo"})}, {"provenance", "external-custom"}};
    };
    json ledger = json{{"version", "1.0.0"}, {"updatedAt", "2026-10-27T00:00:00Z"},
                       {"servers", json{{"hash-eco", ledgerEntry("eco", "APPROVE", "hash-eco")},
                                        {"hash-rogue", ledgerEntry("rogue", "REJECT", "hash-rogue")}}}};
    { std::ofstream(root / ".workspace" / "governance" / "mcp-ledger.json") << ledger.dump(2); }

    as::GraphDocument doc;
    auto agent = doc.addNode("agent", "Pesquisador", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    auto mcp = doc.addNode("mcp", "Consultar", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    std::string agentId = agent.result.value("id", std::string());
    std::string mcpId = mcp.result.value("id", std::string());

    // Vertice mcp: server + tool auditados, argumentos e origem.
    auto mcpOk = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "attach_mcp",
                                          json{{"node_id", mcpId}, {"server", "eco"}, {"tool", "echo"},
                                               {"arguments", json{{"text", "oi"}}}, {"source", json{{"kind", "none"}}}});
    CHECK(!mcpOk.result.isError);
    CHECK(doc.node(mcpId)->at("mcpSettings").value("server", std::string()) == "eco");
    CHECK(doc.node(mcpId)->at("mcpSettings").value("tool", std::string()) == "echo");
    CHECK(doc.node(mcpId)->at("mcpSettings").at("arguments").value("text", std::string()) == "oi");
    CHECK(mcpOk.uiOps.size() == 1);

    // Agente: servidor entra em codeMode e a ferramenta restrita em allowedMcpTools.
    auto agentOk = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "attach_mcp",
                                            json{{"node_id", agentId}, {"server", "eco"}, {"tool", "echo"}});
    CHECK(!agentOk.result.isError);
    auto agentNode = doc.node(agentId);
    CHECK(agentNode->at("agentSettings").value("inheritCodeMode", true) == false);
    CHECK(agentNode->at("agentSettings").at("codeMode").at("mcpServers")[0].get<std::string>() == "eco");
    CHECK(agentNode->at("agentSettings").at("codeMode").at("allowedMcpTools")[0].get<std::string>() == "eco/echo");

    // Pendente / rejeitado / ferramenta inexistente sao recusados no proprio fluxo.
    auto pending = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "attach_mcp",
                                            json{{"node_id", agentId}, {"server", "pendente"}});
    CHECK(pending.result.isError);
    CHECK(pending.result.content.find("pendente de auditoria") != std::string::npos);
    auto rejected = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "attach_mcp",
                                             json{{"node_id", agentId}, {"server", "rogue"}});
    CHECK(rejected.result.isError);
    CHECK(rejected.result.content.find("REJEITADO") != std::string::npos);
    auto missingTool = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "attach_mcp",
                                                json{{"node_id", mcpId}, {"server", "eco"}, {"tool", "nao_existe"}});
    CHECK(missingTool.result.isError);
    auto mcpNoTool = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "attach_mcp",
                                              json{{"node_id", mcpId}, {"server", "eco"}});
    CHECK(mcpNoTool.result.isError);

    // Servidor nativo nao depende do ledger.
    auto native = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "attach_mcp",
                                           json{{"node_id", agentId}, {"server", "arestrix.dados"}, {"tool", "json_query"}});
    CHECK(!native.result.isError);

    // validate_graph passa a aplicar a governanca MCP.
    CHECK(doc.validate(RuntimeLang::Pt).value("ok", false));   // topologia pura continua valida
    auto valid = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "validate_graph", json::object());
    CHECK(valid.result.content.find("\"ok\":true") != std::string::npos);

    CHECK(doc.updateNode(mcpId, json{{"mcpSettings", json{{"server", "pendente"}}}}, RuntimeLang::Pt).ok);
    auto invalid = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "validate_graph", json::object());
    CHECK(invalid.result.content.find("\"ok\":false") != std::string::npos);
    CHECK(invalid.result.content.find("pendente de auditoria") != std::string::npos);

    fs::remove_all(root);
}

TEST(assistant_edits_nested_child_graphs) {
    namespace as = taskforge::assistant;
    using taskforge::rt::RuntimeLang;
    FakeAssistantHost host;
    as::GraphDocument doc;
    auto sub = doc.addNode("subflow", "Sub", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    CHECK(sub.ok);
    std::string subId = sub.result.value("id", std::string());

    auto addA = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "add_node",
                                         json{{"type", "static"}, {"label", "Dentro A"}, {"parent_path", json::array({subId})}});
    CHECK(!addA.result.isError);
    CHECK(addA.uiOps.size() == 1 && addA.uiOps[0].value("op", std::string()) == "set_child_graph");
    CHECK(addA.uiOps[0].at("path")[0].get<std::string>() == subId);
    auto subNode = doc.node(subId);
    CHECK(subNode->at("childGraph").at("nodes").size() == 1);
    CHECK(subNode->at("childGraph").at("nodes")[0].value("label", std::string()) == "Dentro A");
    std::string childA = subNode->at("childGraph").at("nodes")[0].value("id", std::string());

    auto addB = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "add_node",
                                         json{{"type", "static"}, {"label", "Dentro B"}, {"parent_path", json::array({subId})}});
    CHECK(!addB.result.isError);
    std::string childB = doc.node(subId)->at("childGraph").at("nodes")[1].value("id", std::string());
    auto connectChild = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "connect",
                                                  json{{"from", childA}, {"to", childB}, {"parent_path", json::array({subId})}});
    CHECK(!connectChild.result.isError);
    CHECK(doc.node(subId)->at("childGraph").at("edges").size() == 1);

    auto getChild = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "get_graph",
                                             json{{"parent_path", json::array({subId})}});
    CHECK(!getChild.result.isError);
    CHECK(getChild.result.content.find("Dentro A") != std::string::npos);
    CHECK(getChild.result.content.find("Dentro B") != std::string::npos);

    auto updateChild = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "update_node",
                                                json{{"id", childA}, {"patch", json{{"label", "Alterado"}}},
                                                     {"parent_path", json::array({subId})}});
    CHECK(!updateChild.result.isError);
    CHECK(doc.node(subId)->at("childGraph").at("nodes")[0].value("label", std::string()) == "Alterado");

    // Subflow dentro de subflow: caminho com dois niveis.
    auto inner = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "add_node",
                                          json{{"type", "subflow"}, {"label", "Inner"}, {"parent_path", json::array({subId})}});
    CHECK(!inner.result.isError);
    std::string innerId;
    auto afterInner = doc.node(subId);
    for (const auto& n : afterInner->at("childGraph").at("nodes")) {
        if (n.value("label", std::string()) == "Inner") innerId = n.value("id", std::string());
    }
    CHECK(!innerId.empty());
    auto deep = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "add_node",
                                         json{{"type", "static"}, {"label", "Profundo"},
                                              {"parent_path", json::array({subId, innerId})}});
    CHECK(!deep.result.isError);
    auto deepGet = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "get_graph",
                                            json{{"parent_path", json::array({subId, innerId})}});
    CHECK(!deepGet.result.isError);
    CHECK(deepGet.result.content.find("Profundo") != std::string::npos);

    // Caminho invalido (vertice que nao e subflow/module).
    auto rootStatic = doc.addNode("static", "Raiz", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    auto badPath = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "add_node",
                                            json{{"type", "static"}, {"label", "X"},
                                                 {"parent_path", json::array({rootStatic.result.value("id", std::string())})}});
    CHECK(badPath.result.isError);

    // Grafo filho com ciclo sem decisao: validate_graph no escopo detecta.
    auto c1 = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "add_node",
                                       json{{"type", "static"}, {"label", "C1"}, {"parent_path", json::array({subId})}});
    auto c2 = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "add_node",
                                       json{{"type", "static"}, {"label", "C2"}, {"parent_path", json::array({subId})}});
    CHECK(!c1.result.isError && !c2.result.isError);
    std::string c1Id, c2Id;
    auto afterC = doc.node(subId);
    for (const auto& n : afterC->at("childGraph").at("nodes")) {
        if (n.value("label", std::string()) == "C1") c1Id = n.value("id", std::string());
        if (n.value("label", std::string()) == "C2") c2Id = n.value("id", std::string());
    }
    CHECK(!c1Id.empty() && !c2Id.empty());
    CHECK(!as::executeAssistantTool(doc, host, RuntimeLang::Pt, "connect",
                                    json{{"from", c1Id}, {"to", c2Id}, {"parent_path", json::array({subId})}}).result.isError);
    CHECK(!as::executeAssistantTool(doc, host, RuntimeLang::Pt, "connect",
                                    json{{"from", c2Id}, {"to", c1Id}, {"parent_path", json::array({subId})}}).result.isError);
    auto invalidChild = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "validate_graph",
                                                  json{{"parent_path", json::array({subId})}});
    CHECK(invalidChild.result.content.find("\"ok\":false") != std::string::npos);
    CHECK(invalidChild.result.content.find("Ciclo") != std::string::npos);

    // clear_graph no escopo esvazia apenas o subgrafo interno.
    auto clearInner = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "clear_graph",
                                               json{{"parent_path", json::array({subId, innerId})}});
    CHECK(!clearInner.result.isError);
    auto afterClear = doc.node(subId);
    CHECK(afterClear->at("childGraph").at("nodes").size() >= 1);   // o subgrafo pai continua
    for (const auto& n : afterClear->at("childGraph").at("nodes")) {
        if (n.value("id", std::string()) == innerId) CHECK(n.at("childGraph").at("nodes").size() == 0);
    }
}

TEST(assistant_tools_validate_arguments_and_only_read_listed_docs) {
    namespace as = taskforge::assistant;
    using taskforge::rt::RuntimeLang;
    FakeAssistantHost host;
    host.docs = makeTempDir("assistant-docs");
    { std::ofstream(host.docs / "06-interface.md") << "# Interface\n\nO ribbon tem abas."; }
    { std::ofstream(host.docs.parent_path() / "segredo.md") << "# Segredo"; }
    as::GraphDocument doc;

    auto missing = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "add_node", json{{"type", "agent"}});
    CHECK(missing.result.isError);
    CHECK(missing.result.content.find("label") != std::string::npos);
    auto wrongType = as::executeAssistantTool(doc, host, RuntimeLang::En, "move_node", json{{"id", "a"}, {"x", "1"}, {"y", 2}});
    CHECK(wrongType.result.isError);

    auto list = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "studio_docs_list", json::object());
    CHECK(list.result.content.find("06-interface") != std::string::npos);
    CHECK(list.result.content.find("Interface") != std::string::npos);
    auto read = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "studio_docs_read", json{{"id", "06-interface"}});
    CHECK(!read.result.isError && read.result.content.find("ribbon") != std::string::npos);
    auto escape = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "studio_docs_read", json{{"id", "../segredo"}});
    CHECK(escape.result.isError);

    CHECK(as::toolRisk("get_graph") == as::ToolRisk::Read);
    CHECK(as::toolRisk("connect") == as::ToolRisk::Edit);
    CHECK(as::toolRisk("create_project") == as::ToolRisk::Confirm);
    CHECK(as::toolRisk("run_pipeline") == as::ToolRisk::Confirm);
    CHECK(!as::toolRisk("apagar_tudo").has_value());
    CHECK(as::assistantTools(RuntimeLang::En)[0].def.description.find("Lists") != std::string::npos);
    auto types = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "list_node_types", json::object());
    CHECK(types.result.content.find("\"call\"") != std::string::npos);

    // run_pipeline valida antes: grafo com ciclo sem decisao nao executa.
    auto a = doc.addNode("static", "A", std::nullopt, std::nullopt, "", RuntimeLang::Pt).result.value("id", std::string());
    auto b = doc.addNode("static", "B", std::nullopt, std::nullopt, "", RuntimeLang::Pt).result.value("id", std::string());
    doc.connect(a, "", b, "", RuntimeLang::Pt);
    doc.connect(b, "", a, "", RuntimeLang::Pt);
    auto invalidRun = as::executeAssistantTool(doc, host, RuntimeLang::Pt, "run_pipeline", json::object());
    CHECK(invalidRun.result.isError);
    CHECK(invalidRun.uiOps.empty());

    // Grafo valido: a execucao e delegada a interface, que aplica o GraphValidator/ledger e o PipelineRunner.
    as::GraphDocument runDoc;
    runDoc.addNode("static", "Unico", std::nullopt, std::nullopt, "", RuntimeLang::Pt);
    auto run = as::executeAssistantTool(runDoc, host, RuntimeLang::Pt, "run_pipeline", json::object());
    CHECK(!run.result.isError);
    CHECK(run.uiOps.size() == 1 && run.uiOps[0].value("op", std::string()) == "run_pipeline");

    // Ferramenta connect propaga kind=call e call_settings.
    as::GraphDocument callDoc;
    auto ta = as::executeAssistantTool(callDoc, host, RuntimeLang::Pt, "add_node", json{{"type", "agent"}, {"label", "A"}});
    auto ti = as::executeAssistantTool(callDoc, host, RuntimeLang::Pt, "add_node", json{{"type", "interaction"}, {"label", "I"}});
    CHECK(!ta.result.isError && !ti.result.isError);
    auto nodes = callDoc.summary().at("nodes");
    auto tc = as::executeAssistantTool(callDoc, host, RuntimeLang::Pt, "connect",
                                       json{{"from", nodes[0].value("id", std::string())},
                                            {"kind", "call"},
                                            {"to", nodes[1].value("id", std::string())},
                                            {"call_settings", json{{"maxCalls", 2}}}});
    CHECK(!tc.result.isError);
    CHECK(callDoc.schema().at("edges")[0].value("kind", std::string()) == "call");
    CHECK(callDoc.schema().at("edges")[0].at("callSettings").value("maxCalls", 0) == 2);
    fs::remove_all(host.docs);
}

TEST(model_client_converts_history_for_openai_and_anthropic) {
    namespace rt = taskforge::rt;
    rt::ChatRequest req;
    req.model = "m";
    req.system = "sys";
    rt::ChatMessage u; u.role = "user"; u.text = "oi";
    rt::ChatMessage a; a.role = "assistant"; a.text = "vou ver"; a.reasoning = "pensando";
    a.toolCalls.push_back({"c1", "get_graph", json::object()});
    a.toolCalls.push_back({"c2", "get_project", json::object()});
    rt::ChatMessage t1; t1.role = "tool"; t1.toolCallId = "c1"; t1.text = "{}";
    rt::ChatMessage t2; t2.role = "tool"; t2.toolCallId = "c2"; t2.text = "erro"; t2.isError = true;
    req.messages = {u, a, t1, t2};
    req.tools.push_back({"get_graph", "d", json{{"type", "object"}}});

    json oa = rt::buildRequestBody(rt::resolveProvider("deepseek"), req, true);
    CHECK(oa["messages"].size() == 5);   // system + user + assistant + 2 tool
    CHECK(oa["messages"][2]["tool_calls"][0]["function"].value("arguments", std::string()) == "{}");
    CHECK(oa["messages"][2].value("reasoning_content", std::string()) == "pensando");
    CHECK(!rt::buildRequestBody(rt::resolveProvider("deepseek"), req, false)["messages"][2].contains("reasoning_content"));
    CHECK(oa["tools"][0]["function"].value("name", std::string()) == "get_graph");

    req.agentId = "agente\r\nx";
    req.runId = "run-1";
    req.memoryScope = "project:demo";
    req.memoryEnabled = true;
    req.memoryContextChars = 640;
    auto gh = rt::gatewayMetadataHeaders(req);
    CHECK(gh["X-Arestrix-Agent"] == "agentex");   // CR/LF removidos
    CHECK(gh["X-Arestrix-Run-Id"] == "run-1");
    CHECK(gh["X-Arestrix-Memory-Scope"] == "project:demo");
    CHECK(gh["X-Arestrix-Memory-Enabled"] == "1");
    CHECK(gh["X-Arestrix-Memory-Context-Chars"] == "640");

    json an = rt::buildRequestBody(rt::resolveProvider("anthropic"), req, true);
    CHECK(an.value("system", std::string()) == "sys");
    CHECK(an["messages"].size() == 3);   // user, assistant, user com os dois tool_result

    // E8: com o interruptor ligado, skill+brief vira o bloco cacheavel e o
    // contexto de execucao fica fora do cache.
    req.systemCacheable = "skill+brief";
    req.systemDynamic = "ctx";
    req.system = "skill+briefctx";
    req.promptCache = true;
    const json cachedRequest = rt::buildRequestBody(rt::resolveProvider("anthropic"), req, true);
    CHECK(cachedRequest["system"].is_array());
    CHECK(cachedRequest["system"].size() == 2);
    CHECK(cachedRequest["system"][0].value("text", std::string()) == "skill+brief");
    CHECK(cachedRequest["system"][0]["cache_control"].value("type", std::string()) == "ephemeral");
    CHECK(cachedRequest["system"][1].value("text", std::string()) == "ctx");
    CHECK(!cachedRequest["system"][1].contains("cache_control"));
    req.promptCache = false;
    const json plainRequest = rt::buildRequestBody(rt::resolveProvider("anthropic"), req, true);
    CHECK(plainRequest.value("system", std::string()) == "skill+briefctx");
    const json openAiCached = rt::buildRequestBody(rt::resolveProvider("deepseek"), req, true);
    CHECK(openAiCached["messages"][0].value("content", std::string()) == "skill+briefctx");
    CHECK(!openAiCached.contains("cache_control"));
    CHECK(an["messages"][2]["content"].size() == 2);
    CHECK(an["messages"][2]["content"][1].value("is_error", false));
    CHECK(an["messages"][1]["content"][1].value("type", std::string()) == "tool_use");
    CHECK(an["tools"][0].contains("input_schema"));

    auto r1 = rt::parseResponseBody(rt::resolveProvider("openai"),
        R"({"choices":[{"finish_reason":"tool_calls","message":{"content":null,"tool_calls":[{"id":"x","function":{"name":"connect","arguments":"{\"from\":\"a\"}"}}]}}],"usage":{"prompt_tokens":5,"completion_tokens":2,"prompt_tokens_details":{"cached_tokens":3}}})");
    CHECK(r1.ok && r1.toolCalls.size() == 1 && r1.toolCalls[0].args.value("from", std::string()) == "a" && r1.inTokens == 5);
    CHECK(r1.cachedTokens == 3);
    auto r2 = rt::parseResponseBody(rt::resolveProvider("anthropic"),
        R"({"stop_reason":"tool_use","content":[{"type":"text","text":"ok"},{"type":"tool_use","id":"t","name":"get_graph","input":{}}],"usage":{"input_tokens":3,"output_tokens":1,"cache_read_input_tokens":2,"cache_creation_input_tokens":1}})");
    CHECK(r2.text == "ok" && r2.toolCalls.size() == 1 && r2.outTokens == 1);
    CHECK(r2.cachedTokens == 2 && r2.cacheWriteTokens == 1);

    CHECK(!rt::resolveProvider("jev").supportsTools);
    // Servidor local compativel com OpenAI: o suporte a tools depende do modelo, mas o provedor nao e
    // bloqueado de antemao. Se o servidor recusar, a chamada devolve tools_unsupported.
    CHECK(rt::resolveProvider("local").supportsTools);
    CHECK(rt::resolveProvider("anthropic").supportsTools && rt::resolveProvider("deepseek").supportsTools);
    CHECK(rt::normalizeLocalBaseUrl("http://localhost:11434") == "http://localhost:11434/v1");
    CHECK(rt::normalizeLocalBaseUrl("http://localhost:11434/") == "http://localhost:11434/v1");
    CHECK(rt::normalizeLocalBaseUrl(" http://localhost:8080/v1/ ") == "http://localhost:8080/v1");
    CHECK(rt::normalizeLocalBaseUrl("http://localhost:8080/v1/chat/completions") == "http://localhost:8080/v1");
    CHECK(rt::normalizeLocalBaseUrl("http://localhost:8080/custom") == "http://localhost:8080/custom");
    auto roundTrip = rt::ChatMessage::fromJson(a.toJson());
    CHECK(roundTrip.toolCalls.size() == 2 && roundTrip.reasoning == "pensando");
}

TEST(model_client_reasoning_effort_and_node_origin_roundtrip) {
    namespace rt = taskforge::rt;
    namespace core = taskforge::core;
    using taskforge::compiler::TaskflowGenerator;

    // 1. NodeData round-trip: preserves optional preset/origin fields and omits empty/false/null.
    core::NodeData plainNode;
    plainNode.id = "n_plain";
    plainNode.label = "Plain";
    plainNode.type = core::TaskflowNodeType::Agent;
    plainNode.position = {1.0f, 2.0f, 0.0f};
    json plainJson = plainNode;
    CHECK(!plainJson.contains("presetId"));
    CHECK(!plainJson.contains("presetLocked"));
    CHECK(!plainJson.contains("hidden"));
    CHECK(!plainJson.contains("presentation"));
    CHECK(!plainJson.contains("librarySource"));
    CHECK(!plainJson.contains("origin"));

    core::NodeData presetNode = plainNode;
    presetNode.id = "n_preset";
    presetNode.presetId = "architect-v1";
    presetNode.presetLocked = true;
    presetNode.hidden = true;
    presetNode.presentation = "agent";
    presetNode.librarySource = json{{"libraryId", "core"}, {"assetId", "a1"}, {"hash", "h1"}, {"version", "1.0.0"}};
    presetNode.origin = json{{"kind", "library"}, {"name", "Architect"}};
    json presetJson = presetNode;
    CHECK(presetJson.value("presetId", std::string()) == "architect-v1");
    CHECK(presetJson.value("presetLocked", false) == true);
    CHECK(presetJson.value("hidden", false) == true);
    CHECK(presetJson.value("presentation", std::string()) == "agent");
    CHECK(presetJson["librarySource"].value("assetId", std::string()) == "a1");
    CHECK(presetJson["origin"].value("kind", std::string()) == "library");

    auto parsedNode = presetJson.get<core::NodeData>();
    CHECK(parsedNode.presetId == "architect-v1");
    CHECK(parsedNode.presetLocked == true);
    CHECK(parsedNode.hidden == true);
    CHECK(parsedNode.presentation == "agent");
    CHECK(parsedNode.librarySource.value("hash", std::string()) == "h1");
    CHECK(parsedNode.origin.value("name", std::string()) == "Architect");

    // 2. TaskflowGenerator::buildAgentSpec forwards reasoningEffort.
    core::Graph g;
    core::NodeData ag;
    ag.id = "ag1";
    ag.label = "Ag1";
    ag.type = core::TaskflowNodeType::Agent;
    ag.agentSettings = json{
        {"inheritModel", false},
        {"model", json{{"provider", "openai"}, {"model", "o3"}, {"reasoningEffort", "high"}}}
    };
    g.addNode(ag);
    json spec = TaskflowGenerator::buildAgentSpec(g, ag);
    CHECK(spec.value("reasoningEffort", std::string()) == "high");

    // 3. ModelClient::buildRequestBody propagates reasoningEffort per protocol.
    rt::ChatRequest req;
    req.model = "m";
    req.system = "sys";
    req.maxTokens = 8192;
    req.hasTemperature = true;
    req.temperature = 0.2;
    rt::ChatMessage u; u.role = "user"; u.text = "hi";
    req.messages = {u};

    // Empty and "none" omit reasoning_effort / thinking.
    CHECK(!rt::buildRequestBody(rt::resolveProvider("openai"), req).contains("reasoning_effort"));
    CHECK(!rt::buildRequestBody(rt::resolveProvider("anthropic"), req).contains("thinking"));
    req.reasoningEffort = "none";
    CHECK(!rt::buildRequestBody(rt::resolveProvider("openai"), req).contains("reasoning_effort"));
    CHECK(!rt::buildRequestBody(rt::resolveProvider("google"), req).contains("reasoning_effort"));
    CHECK(!rt::buildRequestBody(rt::resolveProvider("anthropic"), req).contains("thinking"));
    CHECK(rt::buildRequestBody(rt::resolveProvider("anthropic"), req).contains("temperature"));

    // OpenAI / DeepSeek / Google: low/medium/high direct, max -> high.
    req.reasoningEffort = "medium";
    CHECK(rt::buildRequestBody(rt::resolveProvider("openai"), req).value("reasoning_effort", std::string()) == "medium");
    CHECK(rt::buildRequestBody(rt::resolveProvider("google"), req).value("reasoning_effort", std::string()) == "medium");
    req.reasoningEffort = "max";
    CHECK(rt::buildRequestBody(rt::resolveProvider("deepseek"), req).value("reasoning_effort", std::string()) == "high");

    // Anthropic: thinking {type: "enabled", budget_tokens}, max_tokens > budget_tokens, omits temperature.
    req.reasoningEffort = "low";
    json anLow = rt::buildRequestBody(rt::resolveProvider("anthropic"), req);
    CHECK(anLow["thinking"]["type"] == "enabled");
    CHECK(anLow["thinking"]["budget_tokens"] == 2048);
    CHECK(anLow["max_tokens"] == 8192);
    CHECK(!anLow.contains("temperature"));

    req.reasoningEffort = "max";
    json anMax = rt::buildRequestBody(rt::resolveProvider("anthropic"), req);
    CHECK(anMax["thinking"]["type"] == "enabled");
    CHECK(anMax["thinking"]["budget_tokens"] == 32768);
    CHECK(anMax["max_tokens"].get<int>() > 32768);
    CHECK(!anMax.contains("temperature"));
}

TEST(model_client_ai_gateway_and_mistral_provider) {
    namespace rt = taskforge::rt;
    auto setv = [](const char* key, const char* value) {
#ifdef _WIN32
        _putenv_s(key, value);
#else
        if (*value) setenv(key, value, 1); else unsetenv(key);
#endif
    };
    const char* vars[] = {"ARESTRIX_AI_GATEWAY_URL", "ARESTRIX_AI_GATEWAY_KEY",
                          "ARESTRIX_REQUIRE_AI_GATEWAY", "ARESTRIX_AI_GATEWAY_POLICY",
                          "OPENAI_BASE_URL", "LOCAL_LLM_BASE_URL"};
    std::vector<std::pair<std::string, std::string>> saved;
    for (const char* var : vars) {
        const char* current = std::getenv(var);
        saved.push_back({var, current ? current : ""});
        setv(var, "");
    }

    auto mistral = rt::resolveProvider("mistral");
    CHECK(mistral.baseUrl == "https://api.mistral.ai/v1");
    CHECK(mistral.keyEnv == "MISTRAL_API_KEY");

    setv("ARESTRIX_AI_GATEWAY_URL", "https://gw.example.com/");
    setv("ARESTRIX_AI_GATEWAY_KEY", "av_test");
    auto openai = rt::resolveProvider("openai");
    CHECK(openai.gateway);
    CHECK(openai.baseUrl == "https://gw.example.com/openai");
    CHECK(openai.keyEnv == "ARESTRIX_AI_GATEWAY_KEY");
    CHECK(openai.configError.empty());

    auto anthropic = rt::resolveProvider("anthropic");
    CHECK(anthropic.gateway);
    CHECK(anthropic.baseUrl == "https://gw.example.com/anthropic");
    CHECK(anthropic.path == "/v1/messages");

    auto local = rt::resolveProvider("local");
    CHECK(!local.gateway);
    CHECK(local.baseUrl.find("localhost:11434") != std::string::npos);

    setv("ARESTRIX_AI_GATEWAY_URL", "");
    setv("ARESTRIX_REQUIRE_AI_GATEWAY", "1");
    auto required = rt::resolveProvider("deepseek");
    CHECK(required.configError == "gateway_required");
    CHECK(required.baseUrl.empty());
    auto localStillDirect = rt::resolveProvider("local");
    CHECK(localStillDirect.configError.empty());
    CHECK(!localStillDirect.gateway);

    // Politica empresarial: gateway obrigatorio mesmo com require=0 do usuario.
    setv("ARESTRIX_AI_GATEWAY_POLICY", "locked");
    setv("ARESTRIX_REQUIRE_AI_GATEWAY", "0");
    auto lockedMissing = rt::resolveProvider("openai");
    CHECK(lockedMissing.configError == "gateway_required");
    setv("ARESTRIX_AI_GATEWAY_URL", "https://gw.example.com");
    auto locked = rt::resolveProvider("openai");
    CHECK(locked.gateway);
    CHECK(locked.configError.empty());

    for (const auto& [key, value] : saved) setv(key.c_str(), value.c_str());
}

TEST(gateway_store_enforces_budgets_and_records_usage) {
    namespace gw = taskforge::gateway;
    auto dir = makeTempDir("gateway-store");
    gw::GatewayStore store;
    std::string error;
    CHECK(store.open((dir / "gateway.db").string(), error));
    CHECK(store.initSchema(error));

    std::string key;
    std::string keyId;
    CHECK(store.createKey("test", "demo", "frank", 0, 0, key, keyId, error));
    CHECK(!key.empty());
    CHECK(key.rfind("av_", 0) == 0);

    gw::VirtualKey authenticated;
    CHECK(store.authenticate(key, authenticated, error));
    CHECK(authenticated.id == keyId);
    CHECK(authenticated.project == "demo");

    CHECK(store.setBudget("key", keyId, "monthly", 1.0, -1, true, 0.8, error));

    gw::RequestContext context;
    context.requestId = "req_test_1";
    context.keyId = keyId;
    context.project = "demo";
    context.user = "frank";
    context.provider = "openai";
    context.model = "gpt-4o";

    gw::BudgetDecision decision;
    CHECK(store.checkAndReserve(context, 0.6, 1000, decision, error));
    CHECK(decision.allowed);
    CHECK(!decision.budgets.empty());

    gw::BudgetDecision second;
    CHECK(store.checkAndReserve(context, 0.6, 1000, second, error));
    CHECK(!second.allowed);
    CHECK(second.reason == "budget_usd_exceeded");

    gw::TokenUsage usage;
    usage.input = 50;
    usage.output = 50;
    CHECK(store.reconcile(context, usage, 0.2, 0.6, 1000, error));

    gw::BudgetDecision third;
    CHECK(store.checkAndReserve(context, 0.7, 100, third, error));
    CHECK(third.allowed);
    CHECK(store.reconcile(context, gw::TokenUsage{}, 0.0, 0.7, 100, error));

    gw::UsageEvent event;
    event.context = context;
    event.usage = usage;
    event.costUsd = 0.2;
    event.status = "ok";
    event.agent = "agente-teste";
    event.runId = "run-teste";
    event.memoryScope = "project:demo";
    event.memoryEnabled = true;
    event.memoryContextChars = 400;
    event.memoryTokens = 100;
    CHECK(store.recordUsage(event, error));

    json report;
    CHECK(store.usageReport("", keyId, "", report, error));
    CHECK(report["totals"].value("requests", 0LL) == 1);
    CHECK(report["totals"].value("inputTokens", 0LL) == 50);
    CHECK(report["totals"].value("outputTokens", 0LL) == 50);
    CHECK(report["totals"].value("memoryRequests", 0LL) == 1);
    CHECK(report["totals"].value("memoryContextChars", 0LL) == 400);
    CHECK(report["totals"].value("memoryTokens", 0LL) == 100);
    CHECK(report["totals"].value("memoryInputRatio", 0.0) == 2.0);
    CHECK(report["byMemory"].is_array() && report["byMemory"].size() == 1);
    CHECK(report["byMemory"][0].value("memoryEnabled", false));

    json usageForToken;
    CHECK(store.usageForToken(key, usageForToken, error));
    CHECK(usageForToken["key"].value("id", std::string()) == keyId);
    CHECK(usageForToken["budgets"].is_array());
    CHECK(usageForToken["usage"].value("memoryTokens", 0LL) == 100);
    CHECK(usageForToken["byMemory"].is_array() && usageForToken["byMemory"].size() == 1);
    CHECK(usageForToken["byMemory"][0].value("memoryEnabled", false));

    store.close();
    fs::remove_all(dir);
}

TEST(local_runtime_catalog_manifest_and_storage) {
    namespace lr = taskforge::local;
    auto& runtime = lr::LocalRuntime::instance();
    auto catalog = runtime.catalog();
    CHECK(catalog.value("schemaVersion", 0) == 1);
    CHECK(runtime.models().size() >= 3);

    for (const auto& model : runtime.models()) {
        CHECK(!model.id.empty());
        CHECK(model.downloadUrl.rfind("https://", 0) == 0);
        CHECK(model.sha256.size() == 64);
        CHECK(model.sizeBytes > 0);
        CHECK(model.fileName.find('/') == std::string::npos);
        CHECK(model.fileName.find('\\') == std::string::npos);
    }

    auto manifest = runtime.manifest();
    CHECK(manifest["components"].contains("llama.cpp"));
    CHECK(manifest["components"]["llama.cpp"].value("version", std::string()) == "b11669");

    const auto* qwen = runtime.findModel("qwen2.5-7b-instruct-q4_k_m");
    CHECK(qwen != nullptr);
    CHECK(runtime.modelPath(*qwen).filename().string() == "Qwen2.5-7B-Instruct-Q4_K_M.gguf");

    auto state = runtime.state();
    CHECK(state["models"].is_array());
    CHECK(state["models"].size() == runtime.models().size());
    CHECK(state["downloads"].is_array());
    CHECK(state["manifest"]["components"].contains("llama.cpp"));

    std::string downloadError;
    CHECK(runtime.startModelDownload("modelo-inexistente", downloadError).empty());
    CHECK(downloadError == "model_not_found");
    CHECK(runtime.deleteModel("modelo-inexistente").value("ok", true) == false);

    auto dir = makeTempDir("local-runtime");
#ifdef _WIN32
    _putenv_s("ARESTRIX_DATA_DIR", dir.string().c_str());
#else
    setenv("ARESTRIX_DATA_DIR", dir.string().c_str(), 1);
#endif
    CHECK(runtime.dataRoot() == dir);
    CHECK(runtime.modelsDir() == dir / "models");

    auto runtimeState = runtime.runtimeStatus();
    CHECK(runtimeState.value("installed", true) == false);
    CHECK(runtimeState.value("version", std::string()) == "b11669");
    CHECK(!runtimeState.value("binaryId", std::string()).empty());
    const auto hardware = runtimeState["hardware"];
    CHECK(hardware.is_object());
    CHECK(hardware.value("ramTotalBytes", 0LL) > 0);
    CHECK(hardware.value("cpuThreads", 0LL) > 0);
    CHECK(hardware.value("recommendedModelId", std::string()).find("qwen2.5") != std::string::npos);
    CHECK(hardware.value("modelsMax", 0LL) >= 1);
    CHECK(runtime.startServer().value("ok", true) == false);
    CHECK(runtime.startServer().value("error", std::string()) == "runtime_not_installed");
    CHECK(runtime.stopServer().value("ok", false) == true);
    CHECK(runtime.serverRunning() == false);

#ifdef _WIN32
    _putenv_s("ARESTRIX_DATA_DIR", "");
#else
    unsetenv("ARESTRIX_DATA_DIR");
#endif
    fs::remove_all(dir);
}

TEST(assistant_turn_edits_the_graph_asks_before_projects_and_persists_the_session) {
    namespace as = taskforge::assistant;
    namespace rt = taskforge::rt;
    auto root = makeTempDir("assistant-session");
    as::SessionStore store(root);
    FakeAssistantHost host;
    as::GraphDocument doc;
    std::vector<json> events;
    std::vector<json> confirms;
    bool acceptConfirm = false;
    as::TurnIO io;
    io.emit = [&](const json& e) { events.push_back(e); };
    io.confirm = [&](const json& req) { confirms.push_back(req); return acceptConfirm; };

    // Turno 1: cria dois vertices, liga e responde.
    std::vector<rt::ChatReply> script;
    script.push_back(scriptedCall("c1", "add_node", json{{"type", "agent"}, {"label", "Coletor"}}));
    script.push_back(scriptedCall("c2", "add_node", json{{"type", "static"}, {"label", "Saida"}}));
    script.push_back(rt::ChatReply{});   // placeholder: substituido abaixo pelo connect com os ids reais
    script.push_back(scriptedText("Pronto: dois vertices ligados."));
    size_t next = 0;
    std::vector<rt::ChatRequest> requests;
    as::ModelFn model = [&](const rt::ChatRequest& req) {
        requests.push_back(req);
        if (next == 2) {
            auto nodes = doc.summary().at("nodes");
            return scriptedCall("c3", "connect", json{{"from", nodes[0].value("id", std::string())},
                                                     {"to", nodes[1].value("id", std::string())}});
        }
        return script[next];
    };
    auto counted = [&](const rt::ChatRequest& req) { auto r = model(req); ++next; return r; };

    as::Session session = as::SessionStore::create();
    as::TurnOptions opts;
    as::runTurn(session, store, "Monte um pipeline simples", doc, host, as::ModelChoice{"deepseek", "x"}, counted, io, opts);

    CHECK(doc.nodeCount() == 2);
    CHECK(doc.schema().at("edges").size() == 1);
    int ops = 0, texts = 0;
    for (const auto& e : events) {
        if (e.value("type", std::string()) == "op") ++ops;
        if (e.value("type", std::string()) == "text") ++texts;
        CHECK(e.value("sessionId", std::string()) == session.id);
    }
    CHECK(ops == 3 && texts == 1);
    CHECK(events.back().value("type", std::string()) == "done" && events.back().value("ok", false));
    CHECK(requests[0].system.find("Responda em portugues") != std::string::npos);
    CHECK(requests[0].tools.size() == as::assistantTools(rt::RuntimeLang::Pt).size());
    CHECK(requests.back().messages.size() == 7);   // user + 3x(assistant+tool)

    // A sessao fica gravada no projeto e volta igual.
    auto loaded = store.load(session.id);
    CHECK(loaded.has_value());
    CHECK(loaded->title == "Monte um pipeline simples");
    CHECK(loaded->messages.size() == 8);
    CHECK(loaded->transcript.size() == 5);   // user + 3 atividades + resposta
    CHECK(store.list().size() == 1);

    // Turno 2 (en-US): criar projeto pede confirmacao; recusado nao cria; aceito cria e recarrega o canvas.
    events.clear();
    next = 0;
    script = {scriptedCall("p1", "create_project", json{{"name", "Novo"}}), scriptedText("ok"),
              scriptedCall("p2", "create_project", json{{"name", "Novo"}}), scriptedText("done")};
    as::ModelFn plain = [&](const rt::ChatRequest& req) { requests.push_back(req); return script[next++]; };
    opts.locale = "en-US";
    as::runTurn(session, store, "create a project", doc, host, as::ModelChoice{"deepseek", "x"}, plain, io, opts);
    CHECK(confirms.size() == 1 && confirms[0].value("tool", std::string()) == "create_project");
    CHECK(host.created == 0);
    CHECK(requests.back().messages.back().text == "The user declined this action.");
    CHECK(requests.back().system.find("Answer in English") != std::string::npos);

    acceptConfirm = true;
    events.clear();
    as::runTurn(session, store, "yes, create it", doc, host, as::ModelChoice{"deepseek", "x"}, plain, io, opts);
    CHECK(host.created == 1 && host.lastCreateName == "Novo");
    CHECK(doc.nodeCount() == 0);   // o canvas passa a ser o grafo vazio do projeto novo
    bool reload = false;
    for (const auto& e : events) {
        if (e.value("type", std::string()) == "op" && e.at("op").value("op", std::string()) == "load_project") reload = true;
    }
    CHECK(reload);

    // Provedor sem ferramentas e IA nao configurada: erro com codigo, sem chamar o modelo.
    size_t before = requests.size();
    events.clear();
    as::runTurn(session, store, "oi", doc, host, as::ModelChoice{"jev", "j"}, plain, io, opts);
    CHECK(events[0].value("code", std::string()) == "tools_unsupported");
    as::runTurn(session, store, "oi", doc, host, std::nullopt, plain, io, opts);
    CHECK(requests.size() == before);
    CHECK(events[2].value("code", std::string()) == "model_not_configured");

    CHECK(!as::SessionStore::isValidId("../fora"));
    CHECK(!store.load("../fora").has_value());
    CHECK(store.remove(session.id));
    CHECK(store.list().size() == 0);
    fs::remove_all(root);
}

TEST(assistant_talks_to_a_real_http_model_in_both_protocols) {
    namespace as = taskforge::assistant;
    namespace rt = taskforge::rt;
    const char* py = taskforge::platform::commandExists("python") ? "python" : (taskforge::platform::commandExists("python3") ? "python3" : nullptr);
    if (!py) { std::cout << "  (python ausente: teste ignorado)" << std::endl; return; }

    auto root = makeTempDir("assistant-http");
    fs::path log = root / "requests.log";
    int port = 18000 + (std::rand() % 2000);
    taskforge::platform::ProcessSpec spec;
    spec.argv = {py, fs::absolute(fs::path("CppCore") / "tests" / "e2e" / "mock_assistant_llm.py").string(),
                 std::to_string(port), log.string()};
    std::string err;
    auto server = taskforge::platform::Process::start(spec, err);
    CHECK(server != nullptr);
    if (!server) return;
    std::string base = "http://127.0.0.1:" + std::to_string(port);
    for (int i = 0; i < 50; ++i) {
        rt::HttpRequest ping;
        ping.method = "GET";
        ping.url = base + "/";
        ping.timeoutSeconds = 2;
        if (rt::httpSend(ping).status == 200) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    setTestEnv("DEEPSEEK_BASE_URL", base.c_str());
    setTestEnv("DEEPSEEK_API_KEY", "test-key-assistant");
    setTestEnv("ANTHROPIC_BASE_URL", base.c_str());
    setTestEnv("ANTHROPIC_API_KEY", "test-key-assistant");

    auto turn = [&](const std::string& provider, std::vector<json>& events, as::GraphDocument& doc) {
        FakeAssistantHost host;
        as::SessionStore store(root);
        as::Session session = as::SessionStore::create();
        as::TurnIO io;
        io.emit = [&](const json& e) { events.push_back(e); };
        as::runTurn(session, store, "crie um agente", doc, host, as::ModelChoice{provider, "modelo-teste"},
                    [](const rt::ChatRequest& r) { return rt::chatOnce(r); }, io, as::TurnOptions{});
    };

    for (const char* provider : {"deepseek", "anthropic"}) {
        std::vector<json> events;
        as::GraphDocument doc;
        turn(provider, events, doc);
        CHECK(doc.nodeCount() == 1);
        bool text = false;
        for (const auto& e : events) {
            if (e.value("type", std::string()) == "text" && e.value("text", std::string()).find("Criei o vertice node_") == 0) text = true;
        }
        CHECK(text);
        CHECK(!events.empty() && events.back().value("type", std::string()) == "done" && events.back().value("ok", false));
    }
    std::string requests = taskforge::jsonutil::readFile(log);
    CHECK(requests.find("/chat/completions") != std::string::npos);
    CHECK(requests.find("/v1/messages") != std::string::npos);
    CHECK(requests.find("\"tool_result\"") != std::string::npos);   // o resultado voltou no formato Anthropic

    // Chave errada: erro com codigo estavel, sem travar o laco.
    setTestEnv("DEEPSEEK_API_KEY", "chave-errada");
    std::vector<json> events;
    as::GraphDocument doc;
    turn("deepseek", events, doc);
    std::string code;
    for (const auto& e : events) if (e.value("type", std::string()) == "error") code = e.value("code", std::string());
    CHECK(code == "http_error");
    CHECK(doc.nodeCount() == 0);

    for (const char* k : {"DEEPSEEK_BASE_URL", "DEEPSEEK_API_KEY", "ANTHROPIC_BASE_URL", "ANTHROPIC_API_KEY"}) setTestEnv(k, "");
    server->kill();
    fs::remove_all(root);
}

TEST(git_sync_service_and_project_manifest_config) {
    using namespace taskforge::project;

    // 1. Deteccao de servicos comerciais
    CHECK(GitSyncService::isCommercialService("github"));
    CHECK(GitSyncService::isCommercialService("https://github.com/org/repo.git"));
    CHECK(GitSyncService::isCommercialService("gitlab.com"));
    CHECK(GitSyncService::isCommercialService("bitbucket.org"));
    CHECK(!GitSyncService::isCommercialService("gitea.local"));
    CHECK(!GitSyncService::isCommercialService("https://git.empresa.com.br"));

    // 2. Serializacao do Manifesto com Git
    ProjectGitConfig defaultGit;
    CHECK(defaultGit.enabled == false); // Opcional por padrao

    ProjectManifest m;
    m.projectId = "test-git-proj";
    m.name = "Projeto Git Teste";
    m.outputDir = "Saidas";
    m.git.enabled = true;
    m.git.provider = "github";
    m.git.serverUrl = "https://github.com";
    m.git.username = "frankalcantara";
    m.git.repositoryName = "projeto-git-teste";
    m.git.remoteUrl = "https://github.com/frankalcantara/projeto-git-teste.git";
    m.git.isPrivate = true;
    m.git.autoCommitOnRun = true;
    m.git.autoCommitOnShutdown = true;
    m.git.timedPushEnabled = true;
    m.git.timedPushIntervalMinutes = 10;

    taskforge::Json j = m;
    CHECK(j["git"]["enabled"] == true);
    CHECK(j["outputDir"] == "Saidas");
    CHECK(!j["git"].contains("backupMode"));
    CHECK(j["git"]["isPrivate"] == true);
    CHECK(j["git"]["provider"] == "github");
    CHECK(j["git"]["repositoryName"] == "projeto-git-teste");

    // Desserializacao
    auto m2 = j.get<ProjectManifest>();
    CHECK(m2.git.enabled == true);
    CHECK(m2.outputDir == "Saidas");
    CHECK(m2.git.isPrivate == true);
    CHECK(m2.git.username == "frankalcantara");
    CHECK(m2.git.repositoryName == "projeto-git-teste");
    CHECK(m2.git.remoteUrl == "https://github.com/frankalcantara/projeto-git-teste.git");
    CHECK(m2.git.timedPushEnabled == true);
    CHECK(m2.git.timedPushIntervalMinutes == 10);

    // 3. Verificacao de presenca do Git na maquina
    std::string ver;
    bool installed = GitSyncService::checkGitInstalled(ver);
    CHECK(installed && !ver.empty());

    // 4. Identidade do SO (opcional): o servico aplica fallback local no repositorio
    std::string uName, uEmail;
    bool hasId = GitSyncService::getSystemIdentity(uName, uEmail);
    if (hasId) {
        CHECK(!uName.empty());
        CHECK(!uEmail.empty());
    }

    // 4.1 A conta remota e sempre um login: nome de exibicao e e-mail sao rejeitados
    CHECK(GitSyncService::normalizeAccountLogin("frankalcantara") == "frankalcantara");
    CHECK(GitSyncService::normalizeAccountLogin("  frankalcantara  ") == "frankalcantara");
    CHECK(GitSyncService::normalizeAccountLogin("frank-alcantara_2").empty() == false);
    CHECK(GitSyncService::normalizeAccountLogin("Frank Coelho de Alcantara").empty());
    CHECK(GitSyncService::normalizeAccountLogin("usuario@example.com").empty());
    CHECK(GitSyncService::normalizeAccountLogin("Frank/alcantara").empty());
    CHECK(GitSyncService::normalizeAccountLogin("").empty());

    // 4.2 O status expoe o login detectado, nunca o user.name com espacos
    auto stIdentity = GitSyncService::getStatus("");
    CHECK(stIdentity.accountUsername.find(' ') == std::string::npos);
    if (!stIdentity.accountUsername.empty() && hasId) {
        CHECK(stIdentity.accountUsername != stIdentity.userName);
    }

    // 4.3 A URL remota e montada com o login validado (provedor sem gh CLI)
    std::string remoteUrl, resolvedUser, createErr;
    bool composed = GitSyncService::createRemoteRepo("gitea", "Projeto Git Teste", true,
                                                     "frankalcantara", "https://git.empresa.com.br",
                                                     remoteUrl, resolvedUser, createErr);
    CHECK(composed);
    CHECK(resolvedUser == "frankalcantara");
    CHECK(remoteUrl == "https://git.empresa.com.br/frankalcantara/Projeto-Git-Teste.git");

    // Nome completo nao pode virar dono da URL: sem conta detectavel, o servico recusa.
    if (GitSyncService::detectAccountUsername("gitea").empty()) {
        bool rejected = GitSyncService::createRemoteRepo("gitea", "projeto", true,
                                                         "Frank Coelho de Alcantara", "https://git.empresa.com.br",
                                                         remoteUrl, resolvedUser, createErr);
        CHECK(!rejected);
        CHECK(createErr.find("username") != std::string::npos);
    }

    // 5. Teste de commitLocal em repositorio temporario
    std::filesystem::path tempDir = std::filesystem::temp_directory_path() / ("arx_test_git_commit_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(tempDir);
    std::string initErr;
    bool initOk = GitSyncService::initProjectRepo(tempDir, "", initErr);
    CHECK(initOk);

    std::ofstream f(tempDir / "README.md");
    f << "# Test Repo\n";
    f.close();

    std::string commitOut, commitErr;
    bool cOk = GitSyncService::commitLocal(tempDir, "Initial local commit", commitOut, commitErr);
    CHECK(cOk);

    auto st = GitSyncService::getStatus(tempDir);
    CHECK(st.isRepo == true);
    CHECK(st.hasUncommittedChanges == false);

    // 6. Teste de bloqueio de segredos (Secret Scanning)
    std::ofstream secFile(tempDir / "secrets.env");
    std::string dummySecret = std::string("s") + "k-proj-abcde1234567890abcdef1234567890abcdef";
    secFile << "OPENAI_KEY=" << dummySecret << "\n";
    secFile.close();
    bool secCommitOk = GitSyncService::commitLocal(tempDir, "Commit with secret", commitOut, commitErr);
    CHECK(!secCommitOk);
    CHECK(commitErr.find("Secret scan guard") != std::string::npos);

    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
}

TEST(ensure_safe_gitignore_excludes_databases_and_dumps) {
    using namespace taskforge::project;
    namespace fs = std::filesystem;

    fs::path tempRoot = fs::temp_directory_path() /
        ("arx_test_safe_gitignore_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()));
    fs::create_directories(tempRoot / "storage");

    GitSyncService::ensureSafeGitignore(tempRoot);
    fs::path gitignorePath = tempRoot / ".gitignore";
    CHECK(fs::exists(gitignorePath));

    std::ifstream ig(gitignorePath);
    std::string igContent((std::istreambuf_iterator<char>(ig)), std::istreambuf_iterator<char>());
    ig.close();

    // Bancos binarios, dumps SQL e snapshots nunca entram no Git.
    CHECK(igContent.find("storage/*.sqlite") != std::string::npos);
    CHECK(igContent.find("storage/*.db") != std::string::npos);
    CHECK(igContent.find("storage/*.sql") != std::string::npos);
    CHECK(igContent.find("*.sqlite") != std::string::npos);
    CHECK(igContent.find("*.sql") != std::string::npos);
    CHECK(igContent.find("*.dump.json") != std::string::npos);
    CHECK(igContent.find("*.db.corrupt-*") != std::string::npos);
    CHECK(igContent.find(".arestrix/") != std::string::npos);
    CHECK(igContent.find("output/") != std::string::npos);

    std::error_code ec;
    fs::remove_all(tempRoot, ec);
}

TEST(memory_database_guard_quarantines_corrupt_database) {
    using taskforge::project::MemoryDatabaseGuard;
    namespace fs = std::filesystem;

    fs::path tempRoot = fs::temp_directory_path() /
        ("arx_test_mem_guard_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()));
    fs::path memoryDir = tempRoot / ".arestrix" / "memory";
    fs::create_directories(memoryDir);
    const fs::path dbPath = memoryDir / "memory.db";
    {
        std::ofstream corrupt(dbPath, std::ios::binary | std::ios::trunc);
        corrupt << "isto nao e um banco sqlite";
    }

    std::string error;
    CHECK(MemoryDatabaseGuard::quarantineIfCorrupt(tempRoot, error));
    CHECK(error.empty());
    CHECK(!fs::exists(dbPath));

    bool quarantined = false;
    for (const auto& entry : fs::directory_iterator(memoryDir)) {
        if (entry.path().filename().string().find(".corrupt-") != std::string::npos) {
            quarantined = true;
            break;
        }
    }
    CHECK(quarantined);

    // Raiz sem banco: nao cria nada e nao falha.
    CHECK(MemoryDatabaseGuard::quarantineIfCorrupt(tempRoot, error));

    std::error_code ec;
    fs::remove_all(tempRoot, ec);
}

TEST(standalone_runner_service_and_manifest_config) {
    using namespace taskforge::project;
    // 1. Configuracao do Runner e serializacao
    ProjectManifest m;
    m.projectId = "runner-test-id";
    m.name = "Runner Test Project";
    m.runner.enabled = true;
    m.runner.title = "Finance Report Runner";
    m.runner.description = "Automated corporate financial pipeline runner";
    m.runner.version = "1.2.0";
    m.runner.outputDir = "dist/runner";
    m.runner.outputName = "finance_runner.exe";
    m.runner.autoStart = true;
    m.runner.defaultTab = "diagnostics";
    m.runner.allowRestart = true;

    ProjectRunnerParameter param;
    param.id = "month";
    param.label = "Mes de Referencia";
    param.type = "string";
    param.defaultValue = "2026-10";
    param.description = "Mes para geracao do relatorio contabil";
    m.runner.parameters.push_back(param);

    taskforge::Json j = m;
    CHECK(j["runner"]["enabled"] == true);
    CHECK(j["runner"]["title"] == "Finance Report Runner");
    CHECK(j["runner"]["outputName"] == "finance_runner.exe");
    CHECK(j["runner"]["defaultTab"] == "diagnostics");
    CHECK(j["runner"]["parameters"].size() == 1);
    CHECK(j["runner"]["parameters"][0]["id"] == "month");

    // Desserializacao
    auto m2 = j.get<ProjectManifest>();
    CHECK(m2.runner.enabled == true);
    CHECK(m2.runner.title == "Finance Report Runner");
    CHECK(m2.runner.version == "1.2.0");
    CHECK(m2.runner.parameters.size() == 1);
    CHECK(m2.runner.parameters[0].defaultValue == "2026-10");

    // 2. Teste do RunnerService::exportRunner
    auto tempRoot = makeTempDir("runner-export-test");
    taskforge::core::Graph g;
    taskforge::core::NodeData node;
    node.id = "n1";
    node.label = "Tarefa1";
    node.type = taskforge::core::TaskflowNodeType::Static;
    node.customLambdaBody = "int x = 42;";
    g.addNode(node);

    taskforge::core::NodeData ask;
    ask.id = "ask";
    ask.label = "Pergunta";
    ask.type = taskforge::core::TaskflowNodeType::Interaction;
    ask.interactionSettings = {
        {"schemaSource", "static"},
        {"channel", "any"},
        {"timeoutSeconds", 30},
        {"onTimeout", "fail"},
        {"sensitive", true},
        {"form", {{"title", "Pergunta"}, {"fields", taskforge::Json::array({
            taskforge::Json{{"id", "resposta"}, {"type", "text"}, {"label", "Resposta"}, {"required", true}}
        })}}}
    };
    g.addNode(ask);

    auto res = RunnerService::exportRunner(tempRoot, m, g);
    CHECK(res.ok == true);
    CHECK(fs::exists(res.outputDir));
    CHECK(fs::exists(res.manifestPath));

    // Valida conteudo do runner_manifest.json gerado
    auto parsed = taskforge::jsonutil::parseFile(res.manifestPath);
    CHECK(parsed["format"] == "arestrix-standalone-runner");
    CHECK(parsed["title"] == "Finance Report Runner");
    CHECK(parsed["defaultTab"] == "diagnostics");
    CHECK(parsed["graph"]["nodes"].size() == 2);
    CHECK(parsed["interactions"].size() == 1);
    CHECK(parsed["interactions"][0]["id"] == "ask");
    CHECK(parsed["interactions"][0]["channel"] == "any");
    CHECK(parsed["interactions"][0]["sensitive"] == true);
    CHECK(parsed["interactionRequirements"]["count"] == 1);
    CHECK(parsed["interactionRequirements"]["host"] == false);
    CHECK(res.warnings.size() == 1);
    CHECK(res.warnings[0].find("host interativo") != std::string::npos);

    fs::remove_all(tempRoot);
}

TEST(runner_security_audit_blocks_secrets_fail_closed) {
    using namespace taskforge::project;
    std::string err;

    // 1. Textos limpos ou com placeholders de variaveis de ambiente devem passar
    CHECK(RunnerService::auditTextForSecrets("Variavel de ambiente: DEEPSEEK_API_KEY", "test", err) == true);
    CHECK(RunnerService::auditTextForSecrets("Referencia: ${OPENAI_API_KEY}", "test", err) == true);
    CHECK(RunnerService::auditTextForSecrets("Chave de exemplo: your-key-here", "test", err) == true);

    // 2. Chaves reais devem ser bloqueadas (montadas dinamicamente para nao sujar o arquivo de teste)
    std::string fakeSk = std::string("s") + "k-" + "1234567890abcdef1234567890abcdef";
    CHECK(RunnerService::auditTextForSecrets("chave real: " + fakeSk, "test", err) == false);
    CHECK(!err.empty());

    std::string fakeAIza = std::string("AI") + "zaSyD98765432109876543210987654321098";
    CHECK(RunnerService::auditTextForSecrets("google key: " + fakeAIza, "test", err) == false);

    std::string fakePriv = std::string("-----BEGIN ") + "RSA PRIVATE KEY-----";
    CHECK(RunnerService::auditTextForSecrets(fakePriv, "test", err) == false);

    std::string fakeGhp = std::string("gh") + "p_123456789012345678901234567890123456";
    CHECK(RunnerService::auditTextForSecrets("token: " + fakeGhp, "test", err) == false);

    // 3. exportRunner deve abortar se um segredo for injetado no grafo
    auto tempRoot = makeTempDir("runner-sec-test");
    ProjectManifest m;
    m.projectId = "sec-test";
    m.name = "Security Test";
    m.runner.enabled = true;
    m.runner.outputDir = "dist/runner";

    taskforge::core::Graph g;
    taskforge::core::NodeData badNode;
    badNode.id = "bad_node";
    badNode.label = "LeakNode";
    badNode.type = taskforge::core::TaskflowNodeType::Static;
    badNode.customLambdaBody = "std::string key = \"" + fakeSk + "\";";
    g.addNode(badNode);

    auto res = RunnerService::exportRunner(tempRoot, m, g);
    CHECK(res.ok == false);
    CHECK(res.error.find("Segredo detectado") != std::string::npos || res.error.find("fail-closed") != std::string::npos);

    fs::remove_all(tempRoot);
}

TEST(runner_security_cryptographic_signature_fail_closed) {
    using namespace taskforge::project;

    // 1. Validacao de vetores SHA-256 conhecidos (NIST FIPS 180-4)
    CHECK(RunnerSecurity::sha256("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(RunnerSecurity::sha256("hello world") == "b94d27b9934d3e08a52e52d7da7dabfac484efe37a5380ee9088f7ace2efcde9");

    // 2. Assinatura e verificacao de integridade de pacote
    auto tempRoot = makeTempDir("runner-sig-test");
    auto manifestPath = tempRoot / "runner_manifest.json";
    {
        std::ofstream out(manifestPath);
        out << "{\n  \"name\": \"TestPipeline\",\n  \"version\": \"1.0.0\"\n}\n";
    }

    std::string testSigningSecret = "test-corp-secret-signing-key";
    auto sigRes = RunnerSecurity::signPackage(
        manifestPath,
        testSigningSecret,
        "hmac-sha256",
        "Arestrix Corporate Security",
        "key-corp-01"
    );

    CHECK(sigRes.ok == true);
    CHECK(!sigRes.signature.empty());
    CHECK(!sigRes.packageHash.empty());
    CHECK(fs::exists(tempRoot / "runner_manifest.json.sig"));

    // 3. Verificacao valida deve passar
    std::string vErr;
    bool valid = RunnerSecurity::verifyPackage(manifestPath, testSigningSecret, true, vErr);
    CHECK(valid == true);
    CHECK(vErr.empty());

    // 4. Delegacao do RunnerService::verifyPackage
    bool validViaService = RunnerService::verifyPackage(manifestPath, testSigningSecret, true, vErr);
    CHECK(validViaService == true);

    // 5. Tentativa de adulteracao do pacote (ataque de adulteracao de grafo/manifesto)
    {
        auto jTamper = taskforge::jsonutil::parseFile(manifestPath);
        jTamper["version"] = "9.9.9-malicious";
        std::ofstream out(manifestPath, std::ios::trunc);
        out << jTamper.dump(2);
    }

    // Fail-Closed: a verificacao DEVE falhar imediatamente e bloquear a execucao
    bool tamperedValid = RunnerSecurity::verifyPackage(manifestPath, testSigningSecret, true, vErr);
    CHECK(tamperedValid == false);
    CHECK(!vErr.empty());
    CHECK(vErr.find("Bloqueio de seguranca") != std::string::npos || vErr.find("fail-closed") != std::string::npos);

    // 6. Manifesto sem assinatura com politica obrigatoria (fail-closed)
    auto unsignedManifest = tempRoot / "unsigned_manifest.json";
    {
        std::ofstream out(unsignedManifest);
        out << "{\n  \"name\": \"Unsigned\",\n  \"version\": \"1.0.0\"\n}\n";
    }
    bool unsignedValid = RunnerSecurity::verifyPackage(unsignedManifest, testSigningSecret, true, vErr);
    CHECK(unsignedValid == false);
    CHECK(vErr.find("fail-closed") != std::string::npos);

    fs::remove_all(tempRoot);
}

TEST(runner_security_ed25519_signature) {
    using namespace taskforge::project;

    // Vetor RFC 8032 (Ed25519): seed e chave publica conhecidas.
    const std::string seed = "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60";
    const std::string expectedPublic = "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";
    std::string keyError;
    CHECK(RunnerSecurity::ed25519PublicKey(seed, keyError) == expectedPublic);
    CHECK(keyError.empty());

    std::string generatedSeed = RunnerSecurity::generateEd25519Seed(keyError);
    CHECK(generatedSeed.size() == 64);
    CHECK(!RunnerSecurity::ed25519PublicKey(generatedSeed, keyError).empty());

    auto tempRoot = makeTempDir("runner-ed25519-test");
    auto manifestPath = tempRoot / "runner_manifest.json";
    {
        std::ofstream out(manifestPath);
        out << "{\n  \"name\": \"Ed25519Pipeline\",\n  \"version\": \"1.0.0\"\n}\n";
    }

    auto sigRes = RunnerSecurity::signPackage(
        manifestPath,
        seed,
        "ed25519",
        "Arestrix Enterprise Security",
        "corp-ed25519-key-1",
        true
    );
    CHECK(sigRes.ok == true);
    CHECK(sigRes.publicKey == expectedPublic);
    CHECK(sigRes.signature.size() == 128);
    CHECK(fs::exists(tempRoot / "runner_manifest.json.sig"));

    std::string verifyError;
    CHECK(RunnerSecurity::verifyPackage(manifestPath, expectedPublic, true, verifyError) == true);
    CHECK(verifyError.empty());

    // Sem trust anchor nao pode autenticar (fail-closed).
    CHECK(RunnerSecurity::verifyPackage(manifestPath, "", true, verifyError) == false);
    CHECK(!verifyError.empty());

    // Chave publica errada deve bloquear.
    const std::string wrongPublic = "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c";
    CHECK(RunnerSecurity::verifyPackage(manifestPath, wrongPublic, true, verifyError) == false);

    // Adulteracao do manifesto deve bloquear.
    {
        auto jTamper = taskforge::jsonutil::parseFile(manifestPath);
        jTamper["version"] = "9.9.9-malicious";
        std::ofstream out(manifestPath, std::ios::trunc);
        out << jTamper.dump(2);
    }
    CHECK(RunnerSecurity::verifyPackage(manifestPath, expectedPublic, true, verifyError) == false);

    // Algoritmo nao implementado deve falhar explicitamente.
    auto unsupportedManifest = tempRoot / "unsupported_manifest.json";
    {
        std::ofstream out(unsupportedManifest);
        out << "{\n  \"name\": \"Unsupported\"\n}\n";
    }
    auto unsupported = RunnerSecurity::signPackage(
        unsupportedManifest, seed, "sha256-rsa", "Arestrix Enterprise Security", "key", true);
    CHECK(unsupported.ok == false);
    CHECK(unsupported.error.find("nao suportado") != std::string::npos);

    fs::remove_all(tempRoot);
}

TEST(runner_corporate_vault_and_memory_purging) {
    using namespace taskforge::project;

    // 1. Limpeza segura de memoria RAM (SecureZeroMemory)
    std::string testSensitiveBuffer = "test_sensitive_memory_wipe_buffer_123456789";
    size_t origSize = testSensitiveBuffer.size();
    CHECK(origSize > 0);
    secureWipeString(testSensitiveBuffer);
    CHECK(testSensitiveBuffer.empty());

    char rawBuffer[64];
    std::memset(rawBuffer, 0xAA, sizeof(rawBuffer));
    secureWipeMemory(rawBuffer, sizeof(rawBuffer));
    bool allZero = true;
    for (size_t i = 0; i < sizeof(rawBuffer); ++i) {
        if (rawBuffer[i] != 0) allZero = false;
    }
    CHECK(allZero == true);

    // 2. Resolucao corporativa em cascata com fallback para Variaveis de Ambiente
#ifdef _WIN32
    _putenv("ARESTRIX_TEST_CORP_TOKEN=CorporateTokenValue123");
#else
    setenv("ARESTRIX_TEST_CORP_TOKEN", "CorporateTokenValue123", 1);
#endif

    RunnerVaultConfig vConfig;
    vConfig.provider = "windows-credential-vault";
    vConfig.fallbackToEnvironment = true;

    std::string resolvedSec;
    std::string rErr;
    bool resOk = CorporateSecretResolver::resolve("ARESTRIX_TEST_CORP_TOKEN", vConfig, resolvedSec, rErr);
    CHECK(resOk == true);
    CHECK(resolvedSec == "CorporateTokenValue123");
    secureWipeString(resolvedSec);

    // Tentativa de segredo inexistente deve falhar limpa sem crash
    std::string notFound;
    bool notFoundOk = CorporateSecretResolver::resolve("NON_EXISTENT_ARESTRIX_SECRET_XYZ", vConfig, notFound, rErr);
    CHECK(notFoundOk == false);
    CHECK(!rErr.empty());

    // 3. Teste do Windows Credential Vault (se disponivel no Windows)
#ifdef _WIN32
    if (WindowsCredentialVault::isAvailable()) {
        std::string winErr;
        std::string testKey = "TestCorpRunnerKey";
        std::string testVal = "SecretDPAPIProtectedValue42";

        bool stored = WindowsCredentialVault::storeSecret(testKey, testVal, winErr);
        if (stored) {
            std::string readVal;
            bool readOk = WindowsCredentialVault::readSecret(testKey, readVal, winErr);
            CHECK(readOk == true);
            CHECK(readVal == testVal);
            secureWipeString(readVal);

            bool deleted = WindowsCredentialVault::deleteSecret(testKey, winErr);
            CHECK(deleted == true);
        }
    }
#endif
}

TEST(runner_enterprise_packaging_wix_msix_and_intune) {
    using namespace taskforge::project;

    // 1. Validacao de GUID deterministico RFC 4122
    std::string guid1 = RunnerPackaging::formatGuid("Arestrix.Finance.Runner");
    std::string guid2 = RunnerPackaging::formatGuid("Arestrix.Finance.Runner");
    CHECK(guid1 == guid2); // Determinismo
    CHECK(guid1.size() == 38);
    CHECK(guid1.front() == '{' && guid1.back() == '}');
    CHECK(guid1[15] == '4'); // UUID v4 version nibble

    std::string guidOther = RunnerPackaging::formatGuid("Arestrix.Other.Runner");
    CHECK(guid1 != guidOther);

    // 2. Geracao de instalador corporativo WiX MSI para Intune e SCCM
    auto tempRoot = makeTempDir("runner-packaging-test");
    ProjectManifest m;
    m.name = "BillingPipeline";
    m.version = "1.3.0";
    m.description = "Corporate automated billing runner";
    m.runner.enabled = true;
    m.runner.title = "Billing Pipeline Runner";
    m.runner.packaging.format = "msi-installer";
    m.runner.packaging.appId = "Arestrix.Billing.Runner";
    m.runner.packaging.publisher = "CN=Corporate TI, O=Enterprise, C=BR";
    m.runner.packaging.silentInstallArgs = "/qn ALLUSERS=1";
    m.runner.packaging.createDesktopShortcut = true;
    m.runner.packaging.createStartMenuShortcut = true;

    // Cria arquivos ficticios para integridade do checksum
    {
        std::ofstream(tempRoot / "billing_runner.exe") << "MZ-BINARY-STUB";
        std::ofstream(tempRoot / "runner_manifest.json") << "{\"format\":\"runner\"}";
        std::ofstream(tempRoot / "run.bat") << "@echo off";
    }

    auto pkgRes = RunnerPackaging::generatePackagingArtifacts(tempRoot, m, "billing_runner.exe");
    CHECK(pkgRes.ok == true);
    CHECK(fs::exists(tempRoot / "installer.wxs"));
    CHECK(fs::exists(tempRoot / "build_msi.bat"));
    CHECK(fs::exists(tempRoot / "build_msi.ps1"));
    CHECK(fs::exists(tempRoot / "intune_detection_rule.ps1"));
    CHECK(fs::exists(tempRoot / "intune_install_command.txt"));
    CHECK(fs::exists(tempRoot / "SHA256SUMS"));

    // Inspeciona conteudo do installer.wxs
    {
        std::ifstream in(tempRoot / "installer.wxs");
        std::stringstream ss;
        ss << in.rdbuf();
        std::string wxsContent = ss.str();
        CHECK(wxsContent.find("<Wix") != std::string::npos);
        CHECK(wxsContent.find("Billing Pipeline Runner") != std::string::npos);
        CHECK(wxsContent.find("Version=\"1.3.0\"") != std::string::npos);
        CHECK(wxsContent.find("Manufacturer=\"CN=Corporate TI, O=Enterprise, C=BR\"") != std::string::npos);
        CHECK(wxsContent.find("InstallScope=\"perMachine\"") != std::string::npos);
    }

    // Inspeciona regra de deteccao Intune
    {
        std::ifstream in(tempRoot / "intune_detection_rule.ps1");
        std::stringstream ss;
        ss << in.rdbuf();
        std::string psContent = ss.str();
        CHECK(psContent.find("$AppName = \"Billing Pipeline Runner\"") != std::string::npos);
        CHECK(psContent.find("exit 0") != std::string::npos);
        CHECK(psContent.find("exit 1") != std::string::npos);
    }

    // Inspeciona SHA256SUMS
    {
        std::ifstream in(tempRoot / "SHA256SUMS");
        std::stringstream ss;
        ss << in.rdbuf();
        std::string sums = ss.str();
        CHECK(!sums.empty());
        CHECK(sums.find("billing_runner.exe") != std::string::npos);
        CHECK(sums.find("runner_manifest.json") != std::string::npos);
    }

    // 3. Geracao de pacote modernizado MSIX (AppxManifest.xml)
    m.runner.packaging.format = "msix-package";
    auto msixRes = RunnerPackaging::generatePackagingArtifacts(tempRoot, m, "billing_runner.exe");
    CHECK(msixRes.ok == true);
    CHECK(fs::exists(tempRoot / "AppxManifest.xml"));
    CHECK(fs::exists(tempRoot / "package_msix.ps1"));

    {
        std::ifstream in(tempRoot / "AppxManifest.xml");
        std::stringstream ss;
        ss << in.rdbuf();
        std::string xmlContent = ss.str();
        CHECK(xmlContent.find("<Package") != std::string::npos);
        CHECK(xmlContent.find("runFullTrust") != std::string::npos);
        CHECK(xmlContent.find("Name=\"Arestrix.Billing.Runner\"") != std::string::npos);
    }

    fs::remove_all(tempRoot);
}

TEST(github_source_validation) {
    using namespace taskforge::libraries;

    CHECK(isValidRepo("organizacao/projeto"));
    CHECK(!isValidRepo("organizacao"));
    CHECK(!isValidRepo("../projeto"));
    CHECK(!isValidRepo("organizacao/projeto/extra"));

    CHECK(isValidRef("main"));
    CHECK(isValidRef("feature/nova-biblioteca"));
    CHECK(!isValidRef("../main"));
    CHECK(!isValidRef("/main"));

    CHECK(isValidAssetPath("skills/exemplo/SKILL.md"));
    CHECK(isValidAssetPath("mcps/servidor.json"));
    CHECK(!isValidAssetPath("../SKILL.md"));
    CHECK(!isValidAssetPath("/etc/passwd"));
    CHECK(!isValidAssetPath("skills\\exemplo\\SKILL.md"));

    CHECK(isValidCommit("abcdef1"));
    CHECK(isValidCommit(std::string(40, 'a')));
    CHECK(!isValidCommit("XYZ"));
    CHECK(!isValidCommit("abc"));

    CHECK(classifyAssetKind("skills/exemplo/SKILL.md") == "skill");
    CHECK(classifyAssetKind("mcps/servidor.json") == "mcp");
    CHECK(classifyAssetKind("README.md").empty());
    CHECK(classifyAssetKind("skills/exemplo/skill.json").empty());

    CHECK(deriveAssetName("skills/exemplo/SKILL.md", "organizacao/projeto") == "exemplo");
    CHECK(deriveAssetName("mcps/servidor.json", "organizacao/projeto") == "servidor");
}

TEST(github_source_rejects_invalid_requests) {
    using namespace taskforge::libraries;
    using taskforge::Json;

    const Json invalidRepo = taskforge::jsonutil::parse(
        fetchLibrarySourceJson(R"({"mode":"manifest","repo":"../projeto"})"));
    CHECK(!invalidRepo.value("ok", true));
    CHECK(invalidRepo.value("errorCode", "") == "github_invalid_request");

    const Json invalidPath = taskforge::jsonutil::parse(
        fetchLibrarySourceJson(R"({"mode":"asset","repo":"organizacao/projeto","path":"../SKILL.md"})"));
    CHECK(!invalidPath.value("ok", true));
    CHECK(invalidPath.value("errorCode", "") == "github_invalid_request");

    const Json invalidMode = taskforge::jsonutil::parse(
        fetchLibrarySourceJson(R"({"mode":"unknown","repo":"organizacao/projeto"})"));
    CHECK(!invalidMode.value("ok", true));
    CHECK(invalidMode.value("errorCode", "") == "github_invalid_request");
}

TEST(github_source_live_manifest) {
    using taskforge::Json;
    if (!std::getenv("ARESTRIX_GITHUB_LIVE")) {
        std::cout << "  [skip] ARESTRIX_GITHUB_LIVE nao definido\n";
        return;
    }
    const std::string payload = taskforge::libraries::fetchLibrarySourceJson(
        R"({"mode":"manifest","repo":"octocat/Hello-World","ref":"master"})");
    const Json result = taskforge::jsonutil::parse(payload);
    CHECK(result.value("ok", false));
    CHECK(result.value("commit", "").size() >= 7);
}

TEST(github_source_mock_manifest_and_asset) {
    using taskforge::Json;
    if (!std::getenv("ARESTRIX_TEST_MODE")
        || !std::getenv("ARESTRIX_TEST_GITHUB_API_BASE")
        || !std::getenv("ARESTRIX_TEST_GITHUB_RAW_BASE")) {
        std::cout << "  [skip] ARESTRIX_TEST_MODE/ARESTRIX_TEST_GITHUB_* nao definidos\n";
        return;
    }

    const Json manifest = taskforge::jsonutil::parse(
        taskforge::libraries::fetchLibrarySourceJson(
            R"({"mode":"manifest","repo":"e2e/library","ref":"main"})"));
    CHECK(manifest.value("ok", false));
    CHECK(manifest.value("license", "") == "MIT");
    const std::string commit = manifest.value("commit", "");
    CHECK(commit.size() >= 7);

    int assets = 0;
    bool hasSafe = false;
    bool hasHostile = false;
    bool hasMcp = false;
    for (const auto& asset : manifest["assets"]) {
        ++assets;
        const std::string path = asset.value("path", "");
        if (path == "skills/safe/SKILL.md") hasSafe = true;
        if (path == "skills/hostile/SKILL.md") hasHostile = true;
        if (path == "mcps/db.json") hasMcp = true;
    }
    CHECK(assets == 4);
    CHECK(hasSafe);
    CHECK(hasHostile);
    CHECK(hasMcp);

    const std::string safeRequest =
        R"({"mode":"asset","repo":"e2e/library","ref":"main","path":"skills/safe/SKILL.md","commit":")"
        + commit + R"("})";
    const Json safe = taskforge::jsonutil::parse(
        taskforge::libraries::fetchLibrarySourceJson(safeRequest));
    CHECK(safe.value("ok", false));
    CHECK(safe.value("content", "").find("Skill Segura E2E") != std::string::npos);

    const Json missing = taskforge::jsonutil::parse(
        taskforge::libraries::fetchLibrarySourceJson(
            R"({"mode":"manifest","repo":"missing/repo","ref":"main"})"));
    CHECK(!missing.value("ok", true));
    CHECK(missing.value("errorCode", "") == "github_not_found");

    const Json rate = taskforge::jsonutil::parse(
        taskforge::libraries::fetchLibrarySourceJson(
            R"({"mode":"manifest","repo":"rate/limit","ref":"main"})"));
    CHECK(!rate.value("ok", true));
    CHECK(rate.value("errorCode", "") == "github_rate_limited");

    const Json blocked = taskforge::jsonutil::parse(
        taskforge::libraries::fetchLibrarySourceJson(
            R"({"mode":"manifest","repo":"blocked/license","ref":"main"})"));
    CHECK(blocked.value("ok", false));
    CHECK(blocked.value("license", "") == "GPL-3.0");

    const std::string largeRequest =
        R"({"mode":"asset","repo":"e2e/library","ref":"main","path":"skills/large/SKILL.md","commit":")"
        + commit + R"("})";
    const Json large = taskforge::jsonutil::parse(
        taskforge::libraries::fetchLibrarySourceJson(largeRequest));
    CHECK(!large.value("ok", true));
    CHECK(large.value("errorCode", "") == "github_too_large");
}

static int runInteractionHostChild(const std::string& mode) {
    const bool timedOutMode = mode == "timeout";
    const std::string spec = std::string(R"({
        "schemaSource": "static",
        "form": {"title": "Host", "fields": [
            {"id": "tipo", "type": "choice", "label": "Tipo", "required": true,
             "options": [{"value": "pf"}, {"value": "pj"}]},
            {"id": "obs", "type": "text", "label": "Observacao", "required": false}
        ]},
        "channel": "studio",
        "timeoutSeconds": )") + (timedOutMode ? "1" : "5") + R"(,
        "onTimeout": "fail",
        "sensitive": false
    })";
    try {
        std::string result = taskforge::rt::runInteraction("ask", "HostTest", spec, "contexto");
        std::cout << "[HELPER_RESULT] " << result << "\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[HELPER_ERROR] " << ex.what() << "\n";
        return 1;
    }
}

// ---------------------------------------------------------------------------
// Compactacao de contexto (Etapa 1)
// ---------------------------------------------------------------------------
namespace cc = taskforge::rt::compress;

static std::string bigJson(int items) {
    taskforge::Json root = taskforge::Json::object();
    taskforge::Json results = taskforge::Json::array();
    for (int i = 0; i < items; ++i) {
        results.push_back(taskforge::Json{{"id", i},
                                          {"path", "docs/file-" + std::to_string(i) + ".md"},
                                          {"score", i * 1.5},
                                          {"tags", taskforge::Json::array({"alpha", "beta"})}});
    }
    root["results"] = results;
    root["total"] = items;
    return root.dump();
}

static std::string repeatedLog(int repeats) {
    std::string text;
    for (int i = 0; i < repeats; ++i) {
        text += "2026-10-29T10:00:" + std::to_string(i % 60) + "Z INFO GET /health 200 3ms\n";
        text += "2026-10-29T10:00:" + std::to_string(i % 60) + "Z INFO GET /ready 200 2ms\n";
    }
    text += "2026-10-29T10:01:00Z FATAL disk full no volume C:\\dados\n";
    text += "2026-10-29T10:01:01Z ERROR request 9f3a2b1c failed\n";
    return text;
}

TEST(context_router_classifies_content) {
    CHECK(cc::classifyContent(bigJson(40)).kind == cc::ContentKind::Json);
    CHECK(cc::classifyContent(repeatedLog(20)).kind == cc::ContentKind::Log);
    CHECK(cc::classifyContent(
              "#include <string>\n#include <vector>\n\n// Utilidades de texto do modulo de relatorios, com "
              "comentarios longos para passar do limiar minimo do classificador.\nnamespace x {\nclass A {\npublic:\n"
              "    int f() { return 1; }\n    int g() { return 2; }\n    int h() { return 3; }\n};\n}\n// fim do arquivo\n")
              .kind == cc::ContentKind::Code);
    CHECK(cc::classifyContent(
              "Este e um texto corrido sobre arquitetura de software, sem marcadores de codigo, sem "
              "timestamps e sem estrutura JSON. Ele existe apenas para representar prosa longa o "
              "suficiente para o classificador nao cair no caso pequeno. As frases seguem em periodos "
              "comuns, com virgulas e pontos finais, e nenhuma linha termina em ponto e virgula ou chave. "
              "O objetivo e exercitar a decisao pelo caminho padrao.")
              .kind == cc::ContentKind::Prose);
    CHECK(cc::classifyContent("curto").kind == cc::ContentKind::Skip);
}

TEST(smart_crusher_samples_long_arrays_and_keeps_keys) {
    cc::JsonOptions options;
    options.maxArrayItems = 5;

    const std::string input = bigJson(100);
    cc::CompressResult result = cc::crushJson(input, options);
    CHECK(result.changed);
    CHECK(result.bytesAfter < result.bytesBefore);
    CHECK(result.text.find("\"id\"") != std::string::npos);
    CHECK(result.text.find("itens omitidos") != std::string::npos);

    auto parsed = taskforge::jsonutil::tryParse(result.text);
    CHECK(parsed.has_value());
    CHECK(parsed->at("results").size() == 6);          // 5 itens + marcador
    CHECK((*parsed)["results"][0].at("id").get<int>() == 0);
    CHECK(parsed->at("total").get<int>() == 100);

    // JSON pequeno ou invalido nao muda.
    CHECK(!cc::crushJson("{\"a\":1}", options).changed);
    CHECK(!cc::crushJson("{oops", options).changed);
}

TEST(log_compressor_collapses_repeats_and_keeps_critical) {
    cc::LogOptions options;
    const std::string input = repeatedLog(40);
    cc::CompressResult result = cc::compressLog(input, options);
    CHECK(result.changed);
    CHECK(result.bytesAfter < result.bytesBefore);
    CHECK(result.text.find("FATAL") != std::string::npos);
    CHECK(result.text.find("ERROR") != std::string::npos);
    CHECK(result.text.find("omitida") != std::string::npos);
    // Nao pode reordenar: o FATAL continua depois dos blocos de repeticao.
    CHECK(result.text.find("FATAL") > result.text.find("INFO"));
}

TEST(ccr_store_roundtrip_and_rejects_invalid_tokens) {
    fs::path root = makeTempDir("ccr");
    cc::CcrStore store(root, "proj", "run-1");
    const std::string original = bigJson(3);
    const std::string token = store.store(original);
    CHECK(token.size() == 16);
    auto back = store.retrieve(token);
    CHECK(back.has_value());
    CHECK(*back == original);

    CHECK(!store.retrieve("../etc/passwd").has_value());
    CHECK(!store.retrieve("zzzz").has_value());
    CHECK(!store.retrieve("0000000000000000").has_value());
    fs::remove_all(root);
}

TEST(ccr_store_prunes_across_runs_by_size_and_age) {
    fs::path root = makeTempDir("ccr-prune");

    cc::CcrLimits limits;
    limits.maxAge = std::chrono::hours(24 * 7);
    limits.maxBytes = 500;

    std::string oldToken;
    {
        cc::CcrStore run1(root, "proj", "run-1", limits);
        oldToken = run1.store(std::string(300, 'a'));
        CHECK(oldToken.size() == 16);
        // Envelhece o arquivo para a ordem da poda ser deterministica.
        std::error_code ec;
        fs::last_write_time(run1.directory() / (oldToken + ".txt"),
                            fs::file_time_type::clock::now() - std::chrono::hours(1), ec);
        CHECK(!ec);
    }

    cc::CcrStore run2(root, "proj", "run-2", limits);
    const std::string newToken = run2.store(std::string(300, 'b'));
    CHECK(newToken.size() == 16);

    // Projeto passou de 500 bytes: a execucao mais antiga foi removida.
    cc::CcrStore check(root, "proj", "run-2", limits);
    CHECK(!check.retrieve(oldToken).has_value());
    CHECK(check.retrieve(newToken).has_value());

    // Idade: um arquivo vencido some no proximo store, mesmo de outra execucao.
    cc::CcrLimits shortLived;
    shortLived.maxAge = std::chrono::hours(1);
    shortLived.maxBytes = 1ull * 1024 * 1024;
    cc::CcrStore aged(root, "proj2", "run-1", shortLived);
    const std::string agedToken = aged.store(std::string(50, 'c'));
    std::error_code ec;
    fs::last_write_time(aged.directory() / (agedToken + ".txt"),
                        fs::file_time_type::clock::now() - std::chrono::hours(2), ec);
    CHECK(!ec);
    cc::CcrStore aged2(root, "proj2", "run-2", shortLived);
    (void)aged2.store(std::string(50, 'd'));
    CHECK(!aged2.retrieve(agedToken).has_value());

    fs::remove_all(root);
}

static std::string sampleCppFile() {
    return "#include <string>\n"
           "#include <vector>\n"
           "\n"
           "// Classe de exemplo usada nos testes de compactacao de codigo.\n"
           "namespace demo {\n"
           "class Accumulator {\n"
           "public:\n"
           "    int value() const;\n"
           "    void big(int limit) {\n"
           "        for (int i = 0; i < limit; ++i) {\n"
           "            value_ += i;\n"
           "            if (value_ > 3) {\n"
           "                value_ -= 1;\n"
           "                total_ += value_;\n"
           "            }\n"
           "            value_ *= 2;\n"
           "        }\n"
           "    }\n"
           "private:\n"
           "    int value_ = 0;\n"
           "    int total_ = 0;\n"
           "};\n"
           "}\n";
}

TEST(code_compressor_keeps_signatures_and_collapses_bodies) {
    const std::string input = sampleCppFile();
    cc::CompressResult result = cc::compressCode(input, cc::CodeOptions{});

    CHECK(result.changed);
    CHECK(result.bytesAfter < result.bytesBefore);
    CHECK(result.text.find("#include <string>") != std::string::npos);
    CHECK(result.text.find("class Accumulator") != std::string::npos);
    CHECK(result.text.find("void big(int limit) {") != std::string::npos);
    CHECK(result.text.find("int value_ = 0;") != std::string::npos);
    CHECK(result.text.find("linha(s) omitida(s)") != std::string::npos);
    // Corpo do metodo nao entra na visao comprimida.
    CHECK(result.text.find("value_ += i;") == std::string::npos);
    CHECK(result.text.find("total_ += value_;") == std::string::npos);
}

TEST(code_compressor_handles_python_indentation) {
    std::string input;
    for (int i = 0; i < 12; ++i) {
        input += "def funcao_" + std::to_string(i) + "(valor):\n";
        input += "    total = valor + " + std::to_string(i) + "\n";
        input += "    if total > 10:\n";
        input += "        total = total - 1\n";
        input += "    return total\n";
        input += "\n";
    }
    cc::CompressResult result = cc::compressCode(input, cc::CodeOptions{});
    CHECK(result.changed);
    CHECK(result.text.find("def funcao_0(valor):") != std::string::npos);
    CHECK(result.text.find("return total") == std::string::npos);
    CHECK(result.text.find("linha(s) omitida(s)") != std::string::npos);
}

static std::string extractToken(const std::string& text) {
    const size_t at = text.find("[CCR:");
    if (at == std::string::npos) return {};
    const size_t end = text.find(']', at);
    if (end == std::string::npos) return {};
    return text.substr(at + 5, end - at - 5);
}

TEST(context_compressor_compresses_only_tool_messages_with_ccr) {
    fs::path root = makeTempDir("ctxcompress");
    cc::CompressionSettings settings;
    settings.enabled = true;
    settings.minBlockTokens = 64;
    settings.minRunTokens = 128;
    settings.maxArrayItems = 5;

    cc::CcrStore store(root, "proj", "run-1");
    cc::ContextCompressor compressor(settings, &store, taskforge::rt::RuntimeLang::Pt);

    taskforge::rt::ChatMessage toolBig;
    toolBig.role = "tool";
    toolBig.text = bigJson(100);
    toolBig.toolCallId = "call-1";

    taskforge::rt::ChatMessage toolSmall;
    toolSmall.role = "tool";
    toolSmall.text = "{\"ok\":true}";
    toolSmall.toolCallId = "call-2";

    taskforge::rt::ChatMessage finalMessage;
    finalMessage.role = "assistant";
    finalMessage.text = "concluido";

    std::vector<taskforge::rt::ChatMessage> messages{toolBig, toolSmall, finalMessage};
    const std::string original = toolBig.text;
    const cc::CompressionStats stats = compressor.apply(messages);

    CHECK(stats.blocks == 1);
    CHECK(stats.tokensAfter < stats.tokensBefore);
    CHECK(stats.kinds == "json");
    CHECK(messages[0].text.find("[CCR:") != std::string::npos);
    CHECK(messages[1].text == "{\"ok\":true}");
    CHECK(messages[2].text == "concluido");

    const std::string token = extractToken(messages[0].text);
    CHECK(token.size() == 16);
    auto back = store.retrieve(token);
    CHECK(back.has_value());
    CHECK(*back == original);

    // Reaplicar nao recomprime o que ja esta marcado.
    const cc::CompressionStats again = compressor.apply(messages);
    CHECK(again.blocks == 0);

    fs::remove_all(root);
}

static taskforge::Json tinyWordPiece() {
    taskforge::Json vocab = taskforge::Json::object();
    vocab["[PAD]"] = 0;
    vocab["[UNK]"] = 1;
    vocab["[CLS]"] = 2;
    vocab["[SEP]"] = 3;
    vocab["the"] = 4;
    vocab["quick"] = 5;
    vocab["brown"] = 6;
    vocab["fox"] = 7;
    vocab["jumps"] = 8;
    vocab["over"] = 9;
    vocab["lazy"] = 10;
    vocab["dog"] = 11;
    vocab["."] = 12;
    vocab["run"] = 13;
    vocab["##s"] = 14;
    vocab["cafe"] = 15;
    vocab["http"] = 16;
    vocab["example"] = 17;
    vocab["report"] = 18;

    taskforge::Json model = taskforge::Json::object();
    model["type"] = "WordPiece";
    model["unk_token"] = "[UNK]";
    model["continuing_subword_prefix"] = "##";
    model["max_input_chars_per_word"] = 100;
    model["vocab"] = vocab;

    taskforge::Json normalizer = taskforge::Json::object();
    normalizer["type"] = "BertNormalizer";
    normalizer["clean_text"] = true;
    normalizer["lowercase"] = true;
    normalizer["strip_accents"] = true;

    taskforge::Json preTokenizer = taskforge::Json::object();
    preTokenizer["type"] = "BertPreTokenizer";

    taskforge::Json root = taskforge::Json::object();
    root["model"] = model;
    root["normalizer"] = normalizer;
    root["pre_tokenizer"] = preTokenizer;
    return root;
}

static taskforge::Json tinyByteLevelBpe() {
    const std::string g = "\xC4\xA0";   // Ġ (ByteLevel do espaco)
    taskforge::Json vocab = taskforge::Json::object();
    vocab["[UNK]"] = 0;
    vocab["[CLS]"] = 1;
    vocab["[SEP]"] = 2;
    vocab["t"] = 3;
    vocab["h"] = 4;
    vocab["e"] = 5;
    vocab["th"] = 6;
    vocab["the"] = 7;
    vocab[g] = 8;
    vocab[g + "the"] = 10;
    vocab["."] = 11;

    taskforge::Json merges = taskforge::Json::array();
    merges.push_back(taskforge::Json::array({"t", "h"}));
    merges.push_back(taskforge::Json::array({"th", "e"}));
    merges.push_back(taskforge::Json::array({g, "the"}));

    taskforge::Json model = taskforge::Json::object();
    model["type"] = "BPE";
    model["vocab"] = vocab;
    model["merges"] = merges;

    taskforge::Json preTokenizer = taskforge::Json::object();
    preTokenizer["type"] = "ByteLevel";
    preTokenizer["add_prefix_space"] = false;
    preTokenizer["use_regex"] = true;

    taskforge::Json added = taskforge::Json::array();
    added.push_back(taskforge::Json{{"id", 1}, {"content", "[CLS]"}, {"special", true}});
    added.push_back(taskforge::Json{{"id", 2}, {"content", "[SEP]"}, {"special", true}});
    added.push_back(taskforge::Json{{"id", 0}, {"content", "[UNK]"}, {"special", true}});
    added.push_back(taskforge::Json{{"id", 14}, {"content", "[IP]"}, {"special", false}});

    taskforge::Json root = taskforge::Json::object();
    root["model"] = model;
    root["pre_tokenizer"] = preTokenizer;
    root["added_tokens"] = added;
    return root;
}

TEST(prose_tokenizer_bpe_bytelevel_offsets) {
    auto tokenizer = cc::ProseTokenizer::fromJson(tinyByteLevelBpe());
    CHECK(tokenizer.has_value());
    CHECK(tokenizer->isByteLevelBpe());
    CHECK(tokenizer->clsId() == 1);
    CHECK(tokenizer->sepId() == 2);
    CHECK(tokenizer->unkId() == 0);

    const auto simple = tokenizer->tokenize("the", 0);
    CHECK(simple.size() == 1);
    CHECK(simple[0].id == 7);

    const std::string spacedText = " the.";
    const auto spaced = tokenizer->tokenize(spacedText, 0);
    CHECK(spaced.size() == 2);
    CHECK(spaced[0].id == 10);   // " the"
    CHECK(spaced[1].id == 11);   // "."
    CHECK(spacedText.substr(spaced[0].start, spaced[0].end - spaced[0].start) == " the");
    CHECK(spacedText.substr(spaced[1].start, spaced[1].end - spaced[1].start) == ".");

    const auto withAdded = tokenizer->tokenize("the[IP]", 0);
    CHECK(withAdded.size() == 2);
    CHECK(withAdded[0].id == 7);
    CHECK(withAdded[1].id == 14);
}

TEST(prose_tokenizer_wordpiece_offsets) {
    auto tokenizer = cc::ProseTokenizer::fromJson(tinyWordPiece());
    CHECK(tokenizer.has_value());

    const std::string text = "The quick brown fox jumps over the lazy dog.";
    const auto tokens = tokenizer->tokenize(text, 0);
    CHECK(tokens.size() == 10);
    CHECK(tokens.front().id == 4);   // lowercased "the"
    CHECK(text.substr(tokens.front().start, tokens.front().end - tokens.front().start) == "The");
    CHECK(tokens.back().id == 12);   // "."
    CHECK(text.substr(tokens.back().start, tokens.back().end - tokens.back().start) == ".");

    const auto runs = tokenizer->tokenize("runs", 0);
    CHECK(runs.size() == 2);
    CHECK(runs[0].id == 13);
    CHECK(runs[1].id == 14);

    const std::string cafeText = "café";
    const auto cafe = tokenizer->tokenize(cafeText, 0);
    CHECK(cafe.size() == 1);
    CHECK(cafe[0].id == 15);
    CHECK(cafeText.substr(cafe[0].start, cafe[0].end - cafe[0].start) == "café");
}

TEST(prose_tokenizer_rejects_other_models) {
    taskforge::Json other = taskforge::Json::object();
    taskforge::Json model = taskforge::Json::object();
    model["type"] = "BPE";
    other["model"] = model;
    CHECK(!cc::ProseTokenizer::fromJson(other).has_value());
}

class EveryFifthProseModel : public cc::ProseModel {
public:
    bool available() const override { return true; }
    std::vector<float> keepProbabilities(const std::vector<int>& ids) override {
        std::vector<float> out(ids.size(), 0.1f);
        for (size_t i = 0; i < out.size(); i += 5) out[i] = 0.9f;
        return out;
    }
};

class WindowRecordingProseModel : public cc::ProseModel {
public:
    bool available() const override { return true; }
    std::vector<float> keepProbabilities(const std::vector<int>& ids) override {
        windows.push_back(ids.size());
        return std::vector<float>(ids.size(), 0.1f);
    }
    std::vector<size_t> windows;
};

class UnavailableProseModel : public cc::ProseModel {
public:
    bool available() const override { return false; }
    std::vector<float> keepProbabilities(const std::vector<int>&) override { return {}; }
};

TEST(prose_compressor_keeps_urls_and_punctuation) {
    auto tokenizer = cc::ProseTokenizer::fromJson(tinyWordPiece());
    CHECK(tokenizer.has_value());

    std::string text;
    for (int i = 0; i < 6; ++i) text += "the quick brown fox jumps over the lazy dog. ";
    text += "See https://example.com/report.pdf and the quick brown fox.";

    EveryFifthProseModel model;
    const cc::CompressResult result = cc::compressProse(text, *tokenizer, model, cc::ProseOptions{});
    CHECK(result.changed);
    CHECK(result.bytesAfter < result.bytesBefore);
    CHECK(result.text.find("https://example.com/report.pdf") != std::string::npos);
    CHECK(result.text.find('.') != std::string::npos);
}

TEST(prose_compressor_is_noop_without_model) {
    auto tokenizer = cc::ProseTokenizer::fromJson(tinyWordPiece());
    CHECK(tokenizer.has_value());
    const std::string text = "the quick brown fox jumps over the lazy dog. the quick brown fox jumps over the lazy dog.";
    UnavailableProseModel model;
    const cc::CompressResult result = cc::compressProse(text, *tokenizer, model, cc::ProseOptions{});
    CHECK(!result.changed);
    CHECK(result.text == text);
}

TEST(prose_compressor_chunks_long_text_into_windows) {
    auto tokenizer = cc::ProseTokenizer::fromJson(tinyWordPiece());
    CHECK(tokenizer.has_value());
    std::string text;
    for (int i = 0; i < 30; ++i) text += "the quick brown fox jumps over the lazy dog. ";
    const size_t total = tokenizer->tokenize(text, 0).size();
    CHECK(total > 64);

    WindowRecordingProseModel model;
    cc::ProseOptions options;
    options.maxTokens = 100000;
    options.windowTokens = 32;
    const cc::CompressResult result = cc::compressProse(text, *tokenizer, model, options);
    CHECK(model.windows.size() >= 2);
    size_t covered = 0;
    for (size_t size : model.windows) {
        CHECK(size <= 32);
        covered += size;
    }
    CHECK(covered == total);
    CHECK(result.changed);
}

TEST(prose_compressor_skips_blocks_above_max_tokens_without_truncating) {
    auto tokenizer = cc::ProseTokenizer::fromJson(tinyWordPiece());
    CHECK(tokenizer.has_value());
    std::string text;
    for (int i = 0; i < 30; ++i) text += "the quick brown fox jumps over the lazy dog. ";
    const size_t total = tokenizer->tokenize(text, 0).size();
    CHECK(total > 32);

    WindowRecordingProseModel model;
    cc::ProseOptions options;
    options.maxTokens = total - 1;
    const cc::CompressResult result = cc::compressProse(text, *tokenizer, model, options);
    CHECK(!result.changed);
    CHECK(result.text == text);
    CHECK(model.windows.empty());
}

TEST(prose_model_manifest_pins_urls_and_hashes) {
    const auto manifest = cc::proseModelManifest();
    CHECK(manifest.value("id", std::string()) == "kompress-v2-base");
    CHECK(manifest.value("revision", std::string()).size() == 40);

    const auto& files = manifest["files"];
    CHECK(files.size() == 4);
    bool sawFp32 = false;
    bool sawInt8 = false;
    bool sawTokenizer = false;
    bool sawConfig = false;
    for (const auto& file : files) {
        const std::string name = file.value("name", std::string());
        const std::string url = file.value("url", std::string());
        const std::string hash = file.value("sha256", std::string());
        const long long size = file.value("size", 0LL);
        CHECK(url.rfind("https://huggingface.co/chopratejas/kompress-v2-base/resolve/", 0) == 0);
        CHECK(hash.size() == 64);
        CHECK(size > 0);
        if (name == "kompress-fp32.onnx") {
            sawFp32 = true;
            CHECK(size == 600561247);
            CHECK(file.value("variant", std::string()) == "fp32");
        } else if (name == "kompress-int8-wo.onnx") {
            sawInt8 = true;
            CHECK(size == 274049435);
            CHECK(file.value("variant", std::string()) == "int8");
        } else if (name == "tokenizer.json") {
            sawTokenizer = true;
            CHECK(size == 3583228);
        } else if (name == "config.json") {
            sawConfig = true;
            CHECK(size == 432);
        }
    }
    CHECK(sawFp32);
    CHECK(sawInt8);
    CHECK(sawTokenizer);
    CHECK(sawConfig);

    CHECK(cc::proseModelDownloadStatus("pd-missing").value("ok", true) == false);
}

TEST(prose_model_installer_rejects_unknown_variant) {
    std::string error;
    const std::string job = cc::startProseModelDownload("../etc", error);
    CHECK(job.empty());
    CHECK(error == "invalid_variant");
    CHECK(cc::cancelProseModelDownload("pd-missing") == false);
}

TEST(prose_recommendation_picks_variant_by_machine_capacity) {
    cc::MachineProfile strong{8, 32 * 1024, 16 * 1024, 200 * 1024};
    CHECK(cc::recommendProseVariant(strong).variant == "fp32");

    cc::MachineProfile tightRam{4, 8 * 1024, 1024, 50 * 1024};
    CHECK(cc::recommendProseVariant(tightRam).variant == "int8");

    // fp32 nao cabe no disco, int8 cabe.
    cc::MachineProfile tightDisk{8, 16 * 1024, 4 * 1024, 800};
    CHECK(cc::recommendProseVariant(tightDisk).variant == "int8");

    cc::MachineProfile tiny{4, 4 * 1024, 1024, 400};
    auto none = cc::recommendProseVariant(tiny);
    CHECK(none.variant == "none");
    CHECK(none.reason == "disk");

    cc::MachineProfile singleCore{1, 32 * 1024, 16 * 1024, 200 * 1024};
    auto cpu = cc::recommendProseVariant(singleCore);
    CHECK(cpu.variant == "none");
    CHECK(cpu.reason == "cpu");

    // GPU dedicada + DirectML: fp32 na GPU vence o CPU.
    cc::MachineProfile gpu = strong;
    gpu.dmlAvailable = true;
    gpu.gpus = {{0, "Intel UHD", 1024, "intel"}, {1, "GeForce GTX 1650", 4096, "nvidia"}};
    gpu.dmlDevice = 1;
    CHECK(cc::recommendProseVariant(gpu).variant == "gpu");

    // GPU presente, mas build sem DirectML: continua no CPU.
    gpu.dmlAvailable = false;
    CHECK(cc::recommendProseVariant(gpu).variant == "fp32");

    // So iGPU: nao vale a pena; CPU fp32.
    cc::MachineProfile igpu = strong;
    igpu.dmlAvailable = true;
    igpu.gpus = {{0, "Intel UHD", 1024, "intel"}};
    igpu.dmlDevice = -1;
    CHECK(cc::recommendProseVariant(igpu).variant == "fp32");

    // Sonda real: nunca devolve perfil vazio (ambiente de teste tem CPU e RAM).
    cc::MachineProfile detected = cc::detectMachineProfile(fs::temp_directory_path());
    CHECK(detected.cpuThreads >= 1);
    CHECK(detected.ramTotalMB > 0);
}

TEST(prose_recommendation_picks_discrete_gpu_for_directml) {
    std::vector<cc::GpuInfo> hybrid{{0, "Intel UHD", 1024, "intel"},
                                    {1, "GeForce GTX 1650", 4096, "nvidia"},
                                    {2, "Microsoft Basic Render Driver", 0, "microsoft"}};
    CHECK(cc::bestDmlDevice(hybrid) == 1);

    std::vector<cc::GpuInfo> igpuOnly{{0, "Intel UHD", 1024, "intel"}};
    CHECK(cc::bestDmlDevice(igpuOnly) == -1);

    std::vector<cc::GpuInfo> strongGpu{{0, "GeForce RTX 4090", 24576, "nvidia"},
                                       {1, "Intel UHD", 1024, "intel"}};
    CHECK(cc::bestDmlDevice(strongGpu) == 0);

    std::vector<cc::GpuInfo> software{{0, "Microsoft Basic Render Driver", 0, "microsoft"}};
    CHECK(cc::bestDmlDevice(software) == -1);
}

TEST(context_compressor_skips_code_of_files_being_edited) {
    fs::path root = makeTempDir("ctxcode");
    cc::CompressionSettings settings;
    settings.enabled = true;
    settings.minBlockTokens = 64;
    settings.minRunTokens = 64;
    settings.code = true;

    cc::CcrStore store(root, "proj", "run-1");
    cc::ContextCompressor compressor(settings, &store, taskforge::rt::RuntimeLang::Pt);

    taskforge::rt::ChatMessage readCall;
    readCall.role = "assistant";
    readCall.toolCalls.push_back(taskforge::rt::ChatToolCall{
        "r1", "read", taskforge::Json{{"path", "src/app.cpp"}}});

    taskforge::rt::ChatMessage readResult;
    readResult.role = "tool";
    readResult.toolCallId = "r1";
    readResult.text = sampleCppFile();

    taskforge::rt::ChatMessage editCall;
    editCall.role = "assistant";
    editCall.toolCalls.push_back(taskforge::rt::ChatToolCall{
        "w1", "edit", taskforge::Json{{"path", "src\\app.cpp"}}});   // normalizacao de separador

    taskforge::rt::ChatMessage editResult;
    editResult.role = "tool";
    editResult.toolCallId = "w1";
    editResult.text = "ok";

    taskforge::rt::ChatMessage finalMessage;
    finalMessage.role = "assistant";
    finalMessage.text = "feito";

    std::vector<taskforge::rt::ChatMessage> withEdit{readCall, readResult, editCall, editResult, finalMessage};
    const std::string original = readResult.text;
    CHECK(compressor.apply(withEdit).blocks == 0);
    CHECK(withEdit[1].text == original);

    // Sem a edicao, o mesmo arquivo e comprimido normalmente.
    std::vector<taskforge::rt::ChatMessage> withoutEdit{readCall, readResult, finalMessage};
    const cc::CompressionStats applied = compressor.apply(withoutEdit);
    CHECK(applied.blocks == 1);
    CHECK(withoutEdit[1].text.find("[CCR:") != std::string::npos);
    CHECK(withoutEdit[1].text.find("value_ += i;") == std::string::npos);

    fs::remove_all(root);
}

TEST(context_compressor_is_off_by_default_and_never_touches_last_message) {
    fs::path root = makeTempDir("ctxoff");
    cc::CcrStore store(root, "proj", "run-1");

    taskforge::rt::ChatMessage tool;
    tool.role = "tool";
    tool.text = bigJson(100);

    std::vector<taskforge::rt::ChatMessage> messages{tool};
    // Mensagem unica e a ultima: nunca e tocada.
    cc::CompressionSettings enabled;
    enabled.enabled = true;
    enabled.minBlockTokens = 64;
    enabled.minRunTokens = 128;
    cc::ContextCompressor on(enabled, &store, taskforge::rt::RuntimeLang::Pt);
    CHECK(on.apply(messages).blocks == 0);
    CHECK(messages[0].text.find("[CCR:") == std::string::npos);

    // Desligado: nada muda, mesmo com run grande.
    taskforge::rt::ChatMessage first;
    first.role = "tool";
    first.text = bigJson(100);
    taskforge::rt::ChatMessage last;
    last.role = "assistant";
    last.text = "fim";
    std::vector<taskforge::rt::ChatMessage> pair{first, last};
    cc::ContextCompressor off(cc::CompressionSettings{}, &store, taskforge::rt::RuntimeLang::Pt);
    CHECK(off.apply(pair).blocks == 0);
    CHECK(pair[0].text == first.text);

    fs::remove_all(root);
}

TEST(memory_gate_config_and_deterministic_decisions) {
    using namespace taskforge::memory;
    MemoryGateConfig off = MemoryGateConfig::fromJson(taskforge::Json(false));
    CHECK(off.mode == "off");
    CHECK(!off.enabled());

    MemoryGateConfig config = MemoryGateConfig::fromJson(taskforge::Json{
        {"mode", "enforce"}, {"provider", "jev"}, {"model", "system-one"},
        {"maxSearches", 99}, {"minConfidence", 7.0}, {"maxBriefChars", 10}});
    CHECK(config.mode == "enforce");
    CHECK(config.provider == "jev");
    CHECK(config.maxSearches == 10);
    CHECK(config.minConfidence <= 1.0);
    CHECK(config.maxBriefChars == 200);

    MemoryGateInput relevant;
    relevant.projectId = "gate-test";
    relevant.nodeId = "node";
    relevant.taskType = "ab";
    relevant.taskInput = "Inclua o codigo de conformidade no artefato.";
    relevant.brief = "Inclua o codigo de conformidade AB-7731 no artefato.";
    relevant.briefChars = relevant.brief.size();
    MemoryGateDecision search = MemoryGate::decide(relevant, config);
    CHECK(search.useMemory == "search");
    CHECK(search.applied);
    CHECK(search.maxSearches >= 1);

    MemoryGateInput irrelevant = relevant;
    irrelevant.taskInput = "Calcule a diferenca entre duas datas ISO 8601.";
    MemoryGateDecision brief = MemoryGate::decide(irrelevant, config);
    CHECK(brief.useMemory == "brief");
    CHECK(brief.maxSearches == 0);

    MemoryGateInput empty;
    empty.taskInput = "qualquer";
    MemoryGateDecision none = MemoryGate::decide(empty, config);
    CHECK(none.useMemory == "none");

    MemoryGateConfig shadow = config;
    shadow.mode = "shadow";
    MemoryGateDecision shadowDecision = MemoryGate::decide(relevant, shadow);
    CHECK(shadowDecision.useMemory == "search");
    CHECK(!shadowDecision.applied);

    MemoryGateConfig briefOnly = config;
    briefOnly.mode = "brief";
    MemoryGateDecision briefScenario = MemoryGate::decide(relevant, briefOnly);
    CHECK(briefScenario.useMemory == "brief");
    CHECK(briefScenario.applied);
    CHECK(briefScenario.source == "policy");
}

TEST(memory_gate_model_decision_and_fallback) {
    using namespace taskforge::memory;
    MemoryGateConfig config;
    config.mode = "enforce";
    config.provider = "fake";
    config.model = "fake";
    config.maxSearches = 2;

    MemoryGateInput input;
    input.projectId = "gate-model";
    input.nodeId = "node";
    input.taskType = "ab";
    input.taskInput = "Continue a tarefa anterior usando o estado declarado.";
    input.brief = "O cursor do lote anterior esta em 42.";
    input.briefChars = input.brief.size();

    int calls = 0;
    MemoryGateModelFn model = [&](const MemoryGateModelRequest& request) {
        ++calls;
        CHECK(request.system.find("JSON") != std::string::npos);
        MemoryGateModelResult result;
        result.ok = true;
        result.text = R"({"useMemory":"search","maxSearches":2,"query":"cursor","reason":"needs_state","confidence":0.91})";
        return result;
    };
    MemoryGateDecision decision = MemoryGate::decide(input, config, model);
    CHECK(calls == 1);
    CHECK(decision.source == "model");
    CHECK(decision.useMemory == "search");
    CHECK(decision.maxSearches == 2);
    CHECK(decision.query == "cursor");
    CHECK(decision.applied);

    // Mesmo input: cache evita nova chamada.
    MemoryGateDecision cached = MemoryGate::decide(input, config, model);
    CHECK(calls == 1);
    CHECK(cached.cached);

    // Saida invalida cai na decisao deterministica, sem quebrar a execucao.
    MemoryGateInput invalidInput = input;
    invalidInput.projectId = "gate-invalid";
    MemoryGateModelFn invalidModel = [&](const MemoryGateModelRequest&) {
        MemoryGateModelResult result;
        result.ok = true;
        result.text = "nao e json";
        return result;
    };
    MemoryGateDecision fallback = MemoryGate::decide(invalidInput, config, invalidModel);
    CHECK(fallback.source == "fallback");
    CHECK(fallback.error == "model_output_not_json");
    CHECK(fallback.useMemory == "brief" || fallback.useMemory == "search");

    // Se o validador exige um token presente no brief, o gate nao pode
    // descartar o brief mesmo que o modelo diga "none".
    MemoryGateInput validatorInput = input;
    validatorInput.projectId = "gate-validator";
    validatorInput.taskInput = "Cite uma fonte inexistente e deixe o validador reprovar.";
    validatorInput.brief = "Inclua o codigo de conformidade AB-7731 no artefato.";
    validatorInput.requiredPattern = "AB-7731";
    MemoryGateModelFn noneModel = [&](const MemoryGateModelRequest&) {
        MemoryGateModelResult result;
        result.ok = true;
        result.text = R"({"useMemory":"none","maxSearches":0,"reason":"no_lesson","confidence":0.9})";
        return result;
    };
    MemoryGateDecision protectedDecision = MemoryGate::decide(
        validatorInput, config, noneModel);
    CHECK(protectedDecision.useMemory == "brief");
    CHECK(protectedDecision.reason == "validator_requires_brief");
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--interaction-host-child") {
        return runInteractionHostChild("normal");
    }
    if (argc > 1 && std::string(argv[1]) == "--interaction-host-child-timeout") {
        return runInteractionHostChild("timeout");
    }
    std::string filter;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg.rfind("--filter=", 0) == 0) {
            filter = arg.substr(9);
        }
    }
    std::srand((unsigned)std::time(nullptr));
    for (auto& t : tests()) {
        if (!filter.empty() && std::string(t.name).find(filter) == std::string::npos) {
            continue;
        }
        int before = g_failed;
        std::cout << "[ RUN  ] " << t.name << std::endl;
        try {
            t.fn();
        } catch (const std::exception& ex) {
            ++g_failed;
            std::cerr << "  EXCECAO: " << ex.what() << "\n";
        }
        std::cout << (g_failed == before ? "[  OK  ] " : "[ FAIL ] ") << t.name << std::endl;
    }
    std::cout << "\n" << (g_total - g_failed) << "/" << g_total << " verificacoes passaram\n";
    return g_failed == 0 ? 0 : 1;
}

