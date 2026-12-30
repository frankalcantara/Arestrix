#include "build/BuildService.hpp"

#include <chrono>
#include <cstring>
#include <fstream>
#include <sstream>

#include "compiler/TaskflowGenerator.hpp"
#include "platform/Process.hpp"
#include "util/Json.hpp"

namespace taskforge {
namespace build {

namespace fs = std::filesystem;

namespace {

const char* kTelemetryPrefix = "[NF_TELEMETRY:AGENT] ";
const char* kInteractionPrefix = "[ARX_INTERACTION] ";

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

bool writeIfChanged(const fs::path& p, const std::string& content) {
    std::error_code ec;
    if (fs::exists(p, ec)) {
        std::ifstream in(p, std::ios::binary);
        std::string cur((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (cur == content) return false;
    }
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << content;
    return true;
}

#ifdef _WIN32
std::string exeName(const std::string& base) { return base + ".exe"; }
#else
std::string exeName(const std::string& base) { return base; }
#endif

std::string escapeRcString(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char c : input) {
        if (c == '\r' || c == '\n' || c == '\t') {
            out.push_back(' ');
        } else if (c == '\\') {
            out += "\\\\";
        } else if (c == '"') {
            out += "\"\"";
        } else if (c >= 0x20) {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::string formatRcVersionComma(const std::string& version) {
    int parts[4] = {1, 0, 0, 0};
    int idx = 0;
    size_t i = 0;
    while (i < version.size() && idx < 4) {
        while (i < version.size() && (version[i] < '0' || version[i] > '9')) {
            if (version[i] == '-' || version[i] == '+') return std::to_string(parts[0]) + "," +
                std::to_string(parts[1]) + "," + std::to_string(parts[2]) + "," + std::to_string(parts[3]);
            ++i;
        }
        if (i >= version.size()) break;
        int val = 0;
        while (i < version.size() && version[i] >= '0' && version[i] <= '9') {
            val = val * 10 + (version[i] - '0');
            if (val > 65535) val = 65535;
            ++i;
        }
        parts[idx++] = val;
        if (i < version.size() && version[i] == '.') ++i;
    }
    return std::to_string(parts[0]) + "," + std::to_string(parts[1]) + "," +
           std::to_string(parts[2]) + "," + std::to_string(parts[3]);
}

bool isReproducibleBuildEnabled() {
    std::string v = platform::getEnv("ARESTRIX_REPRODUCIBLE_BUILD");
    if (v.empty()) return true;
    for (char& c : v) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return !(v == "0" || v == "off" || v == "false" || v == "no");
}

std::string buildGeneratedManifestXml() {
    return
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
        "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\">\r\n"
        "  <trustInfo xmlns=\"urn:schemas-microsoft-com:asm.v3\">\r\n"
        "    <security>\r\n"
        "      <requestedPrivileges>\r\n"
        "        <requestedExecutionLevel level=\"asInvoker\" uiAccess=\"false\"/>\r\n"
        "      </requestedPrivileges>\r\n"
        "    </security>\r\n"
        "  </trustInfo>\r\n"
        "  <compatibility xmlns=\"urn:schemas-microsoft-com:compatibility.v1\">\r\n"
        "    <application>\r\n"
        "      <supportedOS Id=\"{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}\"/>\r\n"
        "    </application>\r\n"
        "  </compatibility>\r\n"
        "  <application xmlns=\"urn:schemas-microsoft-com:asm.v3\">\r\n"
        "    <windowsSettings>\r\n"
        "      <longPathAware xmlns=\"http://schemas.microsoft.com/SMI/2016/WindowsSettings\">true</longPathAware>\r\n"
        "    </windowsSettings>\r\n"
        "  </application>\r\n"
        "</assembly>\r\n";
}

std::string buildGeneratedVersionRc(const core::Graph& graph, const fs::path& projectRoot) {
    const auto& meta = graph.getMetadata();
    std::string productName = meta.graphName;
    std::string description = meta.description;
    std::string version = meta.version;
    std::string company = "Arestrix";
    std::string originalFilename = "pipeline_app.exe";

    std::error_code ec;
    const fs::path manifestPath = projectRoot / "arestrix.project.json";
    if (fs::is_regular_file(manifestPath, ec)) {
        std::ifstream in(manifestPath, std::ios::binary);
        if (in.is_open()) {
            std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (auto parsed = jsonutil::tryParse(raw); parsed && parsed->is_object()) {
                if (productName.empty()) productName = parsed->value("name", std::string());
                if (description.empty()) description = parsed->value("description", std::string());
                if (version.empty()) version = parsed->value("version", std::string());
                if (parsed->contains("runner") && (*parsed)["runner"].is_object()) {
                    const auto& runner = (*parsed)["runner"];
                    if (auto t = runner.value("title", std::string()); !t.empty()) productName = t;
                    if (auto d = runner.value("description", std::string()); !d.empty()) description = d;
                    if (auto v = runner.value("version", std::string()); !v.empty()) version = v;
                    if (auto outName = runner.value("outputName", std::string()); !outName.empty()) {
                        originalFilename = outName;
                        if (originalFilename.size() < 4 ||
                            originalFilename.substr(originalFilename.size() - 4) != ".exe") {
                            originalFilename += ".exe";
                        }
                    }
                    if (runner.contains("packaging") && runner["packaging"].is_object()) {
                        if (auto pub = runner["packaging"].value("publisher", std::string()); !pub.empty()) {
                            company = pub;
                        }
                    }
                }
            }
        }
    }

    if (productName.empty()) productName = "Arestrix Pipeline Runner";
    if (description.empty()) description = productName;
    if (version.empty()) version = "1.0.0";
    std::string internalName = fs::path(originalFilename).stem().string();
    if (internalName.empty()) internalName = "pipeline_app";

    const std::string verComma = formatRcVersionComma(version);
    std::ostringstream rc;
    rc << "// Generated by Arestrix BuildService (Windows VERSIONINFO metadata)\n"
       << "#include <winver.h>\n\n"
       << "VS_VERSION_INFO VERSIONINFO\n"
       << " FILEVERSION " << verComma << "\n"
       << " PRODUCTVERSION " << verComma << "\n"
       << " FILEFLAGSMASK 0x3fL\n"
       << " FILEFLAGS 0x0L\n"
       << " FILEOS VOS_NT_WINDOWS32\n"
       << " FILETYPE VFT_APP\n"
       << " FILESUBTYPE 0x0L\n"
       << "BEGIN\n"
       << "  BLOCK \"StringFileInfo\"\n"
       << "  BEGIN\n"
       << "    BLOCK \"040904b0\"\n"
       << "    BEGIN\n"
       << "      VALUE \"CompanyName\", \"" << escapeRcString(company) << "\"\n"
       << "      VALUE \"FileDescription\", \"" << escapeRcString(description) << "\"\n"
       << "      VALUE \"FileVersion\", \"" << escapeRcString(version) << "\"\n"
       << "      VALUE \"InternalName\", \"" << escapeRcString(internalName) << "\"\n"
       << "      VALUE \"OriginalFilename\", \"" << escapeRcString(originalFilename) << "\"\n"
       << "      VALUE \"ProductName\", \"" << escapeRcString(productName) << "\"\n"
       << "      VALUE \"ProductVersion\", \"" << escapeRcString(version) << "\"\n"
       << "    END\n"
       << "  END\n"
       << "  BLOCK \"VarFileInfo\"\n"
       << "  BEGIN\n"
       << "    VALUE \"Translation\", 0x409, 1200\n"
       << "  END\n"
       << "END\n";
    return rc.str();
}

std::string newRunId() {
    static std::atomic<unsigned long long> counter{0};
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return "run-" + std::to_string(ms) + "-" + std::to_string(++counter);
}

} // namespace

// ---------------------------------------------------------------------------
Toolchain detectToolchain() {
    Toolchain tc;
#ifdef _WIN32
    const char* roots[] = {"ProgramFiles(x86)", "ProgramFiles"};
    for (const char* envName : roots) {
        std::string base = platform::getEnv(envName);
        if (base.empty()) continue;
        fs::path vswhere = fs::path(base) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
        std::error_code ec;
        if (!fs::exists(vswhere, ec)) continue;
        platform::ProcessSpec spec;
        spec.argv = {vswhere.string(), "-latest", "-products", "*", "-requires",
                     "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"};
        auto r = platform::run(spec, 15000);
        std::string vs = r.output;
        while (!vs.empty() && (vs.back() == '\n' || vs.back() == '\r' || vs.back() == ' ')) vs.pop_back();
        if (vs.empty()) continue;
        fs::path vcvars = fs::path(vs) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat";
        if (fs::exists(vcvars, ec)) {
            tc.kind = Toolchain::Kind::Msvc;
            tc.vcvars = vcvars.string();
            tc.description = "MSVC (" + vs + ")";
            return tc;
        }
    }
    if (platform::commandExists("cl")) {
        tc.kind = Toolchain::Kind::Msvc;
        tc.description = "MSVC (cl.exe ja no PATH)";
        return tc;
    }
#else
    if (platform::commandExists("g++")) {
        tc.kind = Toolchain::Kind::Gcc;
        tc.compiler = "g++";
        tc.description = "GCC (g++)";
    } else if (platform::commandExists("clang++")) {
        tc.kind = Toolchain::Kind::Clang;
        tc.compiler = "clang++";
        tc.description = "Clang (clang++)";
    }
#endif
    return tc;
}

RuntimeLayout locateRuntime() {
    RuntimeLayout rt;
    std::vector<fs::path> candidates;
    std::string envHome = platform::getEnv("ARESTRIX_HOME");
    if (!envHome.empty()) candidates.emplace_back(envHome);

    std::vector<fs::path> starts;
    fs::path exe = platform::executablePath();
    if (!exe.empty()) starts.push_back(exe.parent_path());
    std::error_code ec;
    starts.push_back(fs::current_path(ec));
    for (auto s : starts) {
        for (int i = 0; i < 5 && !s.empty(); ++i) {
            candidates.push_back(s);
            s = s.parent_path();
        }
    }

    for (const auto& c : candidates) {
        if (fs::exists(c / "third_party" / "taskflow" / "taskflow" / "taskflow.hpp", ec) &&
            fs::exists(c / "CppCore" / "src" / "rt" / "Runtime.hpp", ec)) {
            rt.home = c;
            break;
        }
    }
    if (rt.home.empty()) {
        rt.error = "Instalacao do Arestrix nao encontrada (defina ARESTRIX_HOME). Execute 'git submodule update --init' "
                   "para obter third_party/taskflow e third_party/simdjson.";
        return rt;
    }

    rt.taskflowInclude = rt.home / "third_party" / "taskflow";
    rt.srcInclude = rt.home / "CppCore" / "src";
    rt.simdjsonInclude = rt.home / "third_party" / "simdjson" / "singleheader";
#ifdef _WIN32
    rt.coreLib = rt.home / "runtime" / "lib" / "arestrix_core.lib";
#else
    rt.coreLib = rt.home / "runtime" / "lib" / "libarestrix_core.a";
#endif
    if (!fs::exists(rt.coreLib, ec)) {
        rt.error = "Biblioteca do runtime nao encontrada: " + rt.coreLib.string() +
                   ". Compile o Arestrix (cmake --build) para gerar arestrix_core.";
        return rt;
    }
    rt.ok = true;
    return rt;
}

// ---------------------------------------------------------------------------
namespace {

BuildResult buildImpl(const core::Graph& graph,
                      const fs::path& projectRoot,
                      const BuildEvents& ev,
                      bool executeAfterCompile,
                      const std::atomic<bool>* cancel) {
    using Clock = std::chrono::steady_clock;
    auto t0 = Clock::now();
    BuildResult result;

    auto log = [&](const std::string& line, bool isErr = false) { if (ev.onLog) ev.onLog(line, isErr); };
    auto phase = [&](const std::string& p, const std::string& m) { if (ev.onPhase) ev.onPhase(p, m); };
    auto finish = [&](bool ok, const std::string& stage, const std::string& error) {
        result.success = ok;
        result.stage = stage;
        result.error = error;
        result.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
        if (ev.onFinished) ev.onFinished(ok, result.exitCode, result.elapsedMs, error);
        return result;
    };

    std::error_code ec;
    if (projectRoot.empty() || !fs::is_directory(projectRoot, ec)) {
        return finish(false, "generate", "Diretorio do projeto invalido: " + projectRoot.string());
    }
    if (graph.getNodes().empty()) {
        return finish(false, "generate", "O grafo esta vazio.");
    }

    // 1. Ambiente: compilador + runtime
    Toolchain tc = detectToolchain();
    if (tc.kind == Toolchain::Kind::None) {
#ifdef _WIN32
        return finish(false, "toolchain", "Compilador C++20 nao encontrado. Instale o Visual Studio (ou Build Tools) com a carga 'Desenvolvimento para Desktop com C++'.");
#else
        return finish(false, "toolchain", "Compilador C++20 nao encontrado. Instale g++ (>= 11) ou clang++.");
#endif
    }
    RuntimeLayout rt = locateRuntime();
    if (!rt.ok) return finish(false, "toolchain", rt.error);

    // 2. Gera o codigo
    phase("compiling", "Gerando C++ Taskflow a partir do grafo (" + tc.description + ")...");
    fs::path buildDir = projectRoot / ".arestrix" / "build";
    fs::create_directories(buildDir, ec);
    fs::create_directories(projectRoot / "workspace", ec);

    std::string source = compiler::TaskflowGenerator::generateSource(graph);
    for (const auto& [rel, content] : compiler::TaskflowGenerator::collectSkillAssets(graph)) {
        writeIfChanged(projectRoot / rel, content);
    }
    writeIfChanged(buildDir / "main.cpp", source);

    std::string subflowSource;
    {
        auto subflowSources = compiler::TaskflowGenerator::generateSubflowSources(graph);
        auto it = subflowSources.find("subflows.cpp");
        fs::path subflowPath = buildDir / "subflows.cpp";
        if (it != subflowSources.end()) {
            subflowSource = it->second;
            writeIfChanged(subflowPath, subflowSource);
        } else {
            fs::remove(subflowPath, ec);
        }
    }

    std::string rcSource;
    std::string manifestSource;
    const bool reproducible = isReproducibleBuildEnabled();
    if (tc.kind == Toolchain::Kind::Msvc) {
        rcSource = buildGeneratedVersionRc(graph, projectRoot);
        manifestSource = buildGeneratedManifestXml();
        writeIfChanged(buildDir / "pipeline_app.rc", rcSource);
        writeIfChanged(buildDir / "pipeline_app.manifest", manifestSource);
    }

    fs::path exePath = buildDir / exeName("pipeline_app");
    fs::path hashFile = buildDir / "main.hash";
    std::string hash = std::to_string(fnv1a(source)) + "|" + std::to_string(fnv1a(subflowSource)) + "|" +
                       std::to_string(fnv1a(rcSource)) + "|" + std::to_string(fnv1a(manifestSource)) + "|" +
                       (reproducible ? "repro=1|" : "repro=0|") + rt.coreLib.string() + "|" +
                       std::to_string(fs::exists(rt.coreLib, ec) ? fs::last_write_time(rt.coreLib, ec).time_since_epoch().count() : 0);
    bool upToDate = false;
    if (fs::exists(exePath, ec) && fs::exists(hashFile, ec)) {
        std::ifstream in(hashFile);
        std::string prev((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        upToDate = (prev == hash);
    }

    // 3. Compila
    if (upToDate) {
        log("[BUILD] Codigo inalterado: reaproveitando o executavel compilado.");
    } else {
        fs::remove(hashFile, ec);
        phase("compiling", "Compilando com " + tc.description + " (C++20, Taskflow)...");
        platform::ProcessSpec spec;
        spec.workingDir = buildDir;
        const bool hasSubflows = !subflowSource.empty();

        if (tc.kind == Toolchain::Kind::Msvc) {
            std::ostringstream cmd;
            cmd << "chcp 65001 >nul && set VSLANG=1033 && ";
            if (!tc.vcvars.empty()) cmd << "call \"" << tc.vcvars << "\" >nul && ";
            cmd << "rc /nologo /c65001 /fo pipeline_app.res pipeline_app.rc && ";
            cmd << "cl /nologo /std:c++20 /EHsc /O2 /MD /utf-8 /permissive- /Zc:__cplusplus /W3 ";
            if (reproducible) cmd << "/Brepro ";
            cmd << "/I\"" << rt.taskflowInclude.string() << "\" /I\"" << rt.srcInclude.string() << "\" "
                << "/I\"" << rt.simdjsonInclude.string() << "\" "
                << "main.cpp " << (hasSubflows ? "subflows.cpp " : "")
                << "/Fe:\"" << exePath.filename().string() << "\" "
                << "/link /nologo ";
            if (reproducible) cmd << "/Brepro /PDBALTPATH:%_PDB% ";
            cmd << "/MANIFEST:EMBED /MANIFESTINPUT:pipeline_app.manifest pipeline_app.res \""
                << rt.coreLib.string() << "\" ";
            // O core pode ter sido compilado com ONNX (instalador oficial). Nesse caso o
            // executavel gerado precisa da import lib; dxgi e sempre necessario pelo detector
            // de GPUs do core.
            const fs::path onnxLib = rt.coreLib.parent_path() / "onnxruntime.lib";
            std::error_code onnxEc;
            if (fs::is_regular_file(onnxLib, onnxEc)) cmd << "\"" << onnxLib.string() << "\" ";
            cmd << "winhttp.lib advapi32.lib ole32.lib shell32.lib user32.lib dxgi.lib";
            spec.shellCommand = cmd.str();
        } else {
            spec.argv = {tc.compiler, "-std=c++20", "-O2", "-pthread"};
            if (reproducible) {
                spec.argv.push_back("-ffile-prefix-map=" + projectRoot.string() + "=.");
                spec.argv.push_back("-ffile-prefix-map=" + rt.home.string() + "=arestrix");
            }
            spec.argv.push_back("-I" + rt.taskflowInclude.string());
            spec.argv.push_back("-I" + rt.srcInclude.string());
            spec.argv.push_back("-I" + rt.simdjsonInclude.string());
            spec.argv.push_back("main.cpp");
            if (hasSubflows) spec.argv.push_back("subflows.cpp");
            spec.argv.push_back(rt.coreLib.string());
            spec.argv.push_back("-o");
            spec.argv.push_back(exePath.filename().string());
        }

        auto cr = platform::run(spec, 15 * 60 * 1000, [&](const std::string& line) {
            if (!line.empty()) log("[BUILD] " + line, line.find("error") != std::string::npos);
        }, cancel);
        if (cr.cancelled) return finish(false, "compile", "Compilacao cancelada.");
        if (!cr.error.empty()) return finish(false, "compile", cr.error);
        if (cr.exitCode != 0 || !fs::exists(exePath, ec)) {
            result.exitCode = cr.exitCode;
            return finish(false, "compile", "A compilacao falhou (codigo " + std::to_string(cr.exitCode) + "). Veja os erros acima.");
        }
        std::ofstream(hashFile, std::ios::trunc) << hash;
        log("[BUILD] Compilacao concluida em " + std::to_string((int)cr.seconds) + " s.");
    }

    // O executavel gerado linka onnxruntime.lib quando o core tem ONNX; a DLL precisa
    // ficar ao lado dele (o diretorio do pai nao entra na busca do Windows).
    if (tc.kind == Toolchain::Kind::Msvc) {
        for (const char* dll : {"onnxruntime.dll", "onnxruntime_providers_shared.dll", "DirectML.dll"}) {
            std::error_code copyEc;
            fs::path source = rt.home / dll;
            if (!fs::is_regular_file(source, copyEc)) source = rt.home / "build" / dll;
            if (fs::is_regular_file(source, copyEc)) {
                fs::copy_file(source, buildDir / dll, fs::copy_options::overwrite_existing, copyEc);
            }
        }
    }

    if (!executeAfterCompile) {
        result.exitCode = 0;
        return finish(true, "compile", "");
    }

    // 4. Executa
    phase("running", "Executando o pipeline...");
    platform::ProcessSpec runSpec;
    runSpec.argv = {exePath.string()};
    runSpec.workingDir = projectRoot;
    const std::string runId = newRunId();
    runSpec.env["ARESTRIX_RUN_ID"] = runId;
    runSpec.env["ARESTRIX_PROJECT_ROOT"] = projectRoot.string();

    // Sem host interativo (CLI, Runner headless, testes): caminho antigo, sem stdin.
    if (!ev.onInteraction) {
        runSpec.env["ARESTRIX_INTERACTION_HOST"] = "";
        auto rr = platform::run(runSpec, 0, [&](const std::string& line) {
            if (line.rfind(kTelemetryPrefix, 0) == 0) {
                if (ev.onTelemetry) ev.onTelemetry(line.substr(std::strlen(kTelemetryPrefix)));
            } else if (line.rfind(kInteractionPrefix, 0) == 0) {
                log("[INTERACTION] Pedido de interacao sem host: o pipeline vai falhar fechado.", true);
            } else if (!line.empty()) {
                log(line, false);
            }
        }, cancel);
        result.exitCode = rr.exitCode;
        if (rr.cancelled) return finish(false, "run", "Execucao cancelada pelo usuario.");
        if (!rr.error.empty()) return finish(false, "run", rr.error);
        if (rr.exitCode != 0) return finish(false, "run", "O pipeline terminou com erro (codigo " + std::to_string(rr.exitCode) + ").");
        return finish(true, "", "");
    }

    // Host interativo: o filho usa stdin/stdout delimitados por linha. O callback do
    // Studio bloqueia nesta thread de build e devolve a resposta; o runtime valida.
    runSpec.captureStdin = true;
    runSpec.env["ARESTRIX_INTERACTION_HOST"] = "1";
    std::string startError;
    auto proc = platform::Process::start(runSpec, startError);
    if (!proc) return finish(false, "run", startError);

    std::string pending;
    bool cancelled = false;
    auto handleLine = [&](const std::string& line) {
        if (line.rfind(kTelemetryPrefix, 0) == 0) {
            if (ev.onTelemetry) ev.onTelemetry(line.substr(std::strlen(kTelemetryPrefix)));
            return;
        }
        if (line.rfind(kInteractionPrefix, 0) == 0) {
            auto request = jsonutil::tryParse(line.substr(std::strlen(kInteractionPrefix)));
            if (!request || !request->is_object()) {
                log("[INTERACTION] Pedido de interacao invalido recebido do runtime.", true);
                return;
            }
            const std::string requestId = request->value("requestId", std::string());
            Json reply = Json::object();
            try {
                std::string raw = ev.onInteraction(request->dump(), cancel);
                auto parsed = jsonutil::tryParse(raw);
                if (parsed && parsed->is_object()) reply = *parsed;
                else reply["error"] = "Host devolveu uma resposta invalida.";
            } catch (const std::exception& ex) {
                reply["error"] = std::string("Falha no host de interacao: ") + ex.what();
            }
            if (!reply.contains("requestId")) reply["requestId"] = requestId;
            if (!proc->writeStdin("[ARX_ANSWER] " + reply.dump() + "\n")) {
                log("[INTERACTION] Nao foi possivel responder ao runtime (stdin fechado).", true);
            }
            return;
        }
        if (!line.empty()) log(line, false);
    };
    auto flushLines = [&](bool final) {
        size_t pos;
        while ((pos = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, pos);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            pending.erase(0, pos + 1);
            handleLine(line);
        }
        if (final && !pending.empty()) {
            handleLine(pending);
            pending.clear();
        }
    };

    while (true) {
        std::string chunk;
        platform::ReadStatus st = proc->read(chunk, 50);
        if (!chunk.empty()) {
            pending += chunk;
            flushLines(false);
        }
        if (st == platform::ReadStatus::Eof) break;
        if (cancel && cancel->load()) {
            cancelled = true;
            proc->kill();
            break;
        }
    }
    if (cancelled) {
        std::string chunk;
        while (proc->read(chunk, 20) == platform::ReadStatus::Data) {
            pending += chunk;
            chunk.clear();
        }
    }
    flushLines(true);

    int code = -1;
    if (!proc->wait(cancelled ? 3000 : 600000, code)) {
        proc->kill();
        proc->wait(3000, code);
    }
    result.exitCode = code;
    if (cancelled) return finish(false, "run", "Execucao cancelada pelo usuario.");
    if (code != 0) return finish(false, "run", "O pipeline terminou com erro (codigo " + std::to_string(code) + ").");
    return finish(true, "", "");
}

} // namespace

BuildResult buildOnly(const core::Graph& graph,
                      const fs::path& projectRoot,
                      const BuildEvents& ev,
                      const std::atomic<bool>* cancel) {
    return buildImpl(graph, projectRoot, ev, false, cancel);
}

BuildResult buildAndRun(const core::Graph& graph,
                        const fs::path& projectRoot,
                        const BuildEvents& ev,
                        const std::atomic<bool>* cancel) {
    return buildImpl(graph, projectRoot, ev, true, cancel);
}

// ---------------------------------------------------------------------------
BuildService& BuildService::instance() {
    static BuildService svc;
    return svc;
}

BuildService::~BuildService() {
    cancel_ = true;
    if (worker_.joinable()) worker_.join();
}

bool BuildService::start(const core::Graph& graph, const fs::path& projectRoot, BuildEvents events) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (running_.load()) return false;
    if (worker_.joinable()) worker_.join();
    cancel_ = false;
    running_ = true;
    worker_ = std::thread([this, graph, projectRoot, events]() {
        try {
            buildAndRun(graph, projectRoot, events, &cancel_);
        } catch (const std::exception& ex) {
            if (events.onFinished) events.onFinished(false, -1, 0, std::string("Erro interno: ") + ex.what());
        }
        running_ = false;
    });
    return true;
}

void BuildService::stop() {
    cancel_ = true;
}

void BuildService::join() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (worker_.joinable()) worker_.join();
}

} // namespace build
} // namespace taskforge
