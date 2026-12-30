#include "TaskflowGenerator.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <functional>
#include <set>
#include <sstream>
#include <stdexcept>

namespace taskforge {
namespace compiler {

using json = taskforge::Json;

// ---------------------------------------------------------------------------
// Utilitarios
// ---------------------------------------------------------------------------
std::string TaskflowGenerator::sanitizeIdentifier(const std::string& id) {
    std::string sanitized = id;
    for (char& c : sanitized) {
        if (!std::isalnum(static_cast<unsigned char>(c))) {
            c = '_';
        }
    }
    return sanitized;
}

std::string TaskflowGenerator::cppString(const std::string& text) {
    static const char* hex = "0123456789abcdef";
    std::string out = "\"";
    for (unsigned char c : text) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '?':  out += "\\?"; break;   // evita trigraphs
            default:
                if (c < 0x20) {
                    out += "\\x";
                    out += hex[c >> 4];
                    out += hex[c & 0xF];
                    out += "\"\"";   // encerra a sequencia hexadecimal
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += "\"";
    return out;
}

std::string TaskflowGenerator::indent(const std::string& text, int spaces) {
    std::string pad(spaces, ' ');
    std::stringstream ss(text);
    std::string line;
    std::string result;
    bool first = true;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!first) result += "\n";
        result += pad + line;
        first = false;
    }
    return result;
}

namespace {

// Vertices cujo corpo devolve o indice do sucessor (condition) ou do caso (switch): unicos que podem fechar lacos.
bool isBranching(const core::NodeData& node) {
    return node.type == core::TaskflowNodeType::Condition || node.type == core::TaskflowNodeType::Switch;
}

// Texto seguro para comentarios de uma linha (sem quebras de linha).
std::string commentSafe(std::string s) {
    for (char& c : s) {
        if (c == '\n' || c == '\r') c = ' ';
    }
    return s;
}

// Literal de string bruta dividido em pedacos (limite de ~16 KB por literal no MSVC).
std::string rawLiteral(const std::string& text) {
    std::string delim = "ARX";
    while (text.find(")" + delim + "\"") != std::string::npos) delim += "X";
    const size_t chunk = 6000;
    std::string out;
    for (size_t pos = 0; pos < text.size() || pos == 0; pos += chunk) {
        if (pos) out += "\n      ";
        out += "R\"" + delim + "(" + text.substr(pos, chunk) + ")" + delim + "\"";
        if (text.empty()) break;
    }
    return out;
}

std::vector<std::string> sortedNodeIds(const core::Graph& graph) {
    std::vector<std::string> ids;
    for (const auto& p : graph.getNodes()) ids.push_back(p.first);
    std::sort(ids.begin(), ids.end());
    return ids;
}

std::vector<const core::EdgeData*> sortedEdges(const core::Graph& graph) {
    std::vector<const core::EdgeData*> edges;
    for (const auto& p : graph.getEdges()) edges.push_back(&p.second);
    std::sort(edges.begin(), edges.end(), [](const core::EdgeData* a, const core::EdgeData* b) { return a->id < b->id; });
    return edges;
}

// Nome de variavel unico por no (ids diferentes podem sanitizar para o mesmo texto).
std::map<std::string, std::string> buildVarNames(const std::vector<std::string>& ids) {
    std::map<std::string, std::string> names;
    std::set<std::string> used;
    for (const auto& id : ids) {
        std::string base = "task_" + TaskflowGenerator::sanitizeIdentifier(id);
        std::string name = base;
        int n = 2;
        while (!used.insert(name).second) name = base + "_" + std::to_string(n++);
        names[id] = name;
    }
    return names;
}

// Arestas de retorno: marcadas pela UI ou que fecham um ciclo (DFS). Somente arestas
// que saem de nos de condicao podem formar lacos validos em Taskflow.
std::set<std::string> computeLoopEdges(const core::Graph& graph, const std::vector<std::string>& ids) {
    std::set<std::string> loops;
    const auto edges = sortedEdges(graph);
    std::map<std::string, std::vector<const core::EdgeData*>> out;
    std::map<std::string, int> incoming;
    for (const auto* e : edges) {
        if (e->kind == core::EdgeKind::Call) continue;   // chamada nao e dependencia de fluxo
        if (e->isFeedbackLoop) { loops.insert(e->id); continue; }
        out[e->sourceNodeId].push_back(e);
        incoming[e->targetNodeId]++;
    }

    // Passo 1: arestas que saem de uma condicao e voltam para um no que alcanca essa mesma
    // condicao sao lacos validos de Taskflow (independe de qual no e a raiz do grafo).
    auto reaches = [&](const std::string& from, const std::string& to, const std::string& skipEdge) {
        std::set<std::string> seen{from};
        std::vector<std::string> stack{from};
        while (!stack.empty()) {
            std::string u = stack.back();
            stack.pop_back();
            if (u == to) return true;
            for (const auto* e : edges) {
                if (e->kind == core::EdgeKind::Call) continue;
                if (e->sourceNodeId != u || e->id == skipEdge || loops.count(e->id)) continue;
                if (seen.insert(e->targetNodeId).second) stack.push_back(e->targetNodeId);
            }
        }
        return false;
    };
    for (const auto& id : ids) {
        const auto& node = graph.getNodes().at(id);
        if (!isBranching(node)) continue;
        for (const auto* e : edges) {
            if (e->kind == core::EdgeKind::Call) continue;
            if (e->sourceNodeId != id || loops.count(e->id)) continue;
            if (reaches(e->targetNodeId, id, e->id)) loops.insert(e->id);
        }
    }
    out.clear();
    incoming.clear();
    for (const auto* e : edges) {
        if (e->kind == core::EdgeKind::Call) continue;
        if (loops.count(e->id)) continue;
        out[e->sourceNodeId].push_back(e);
        incoming[e->targetNodeId]++;
    }

    // Passo 2: qualquer ciclo restante (invalido) e quebrado por DFS para nao travar a execucao.
    std::map<std::string, int> color;   // 0 branco, 1 cinza, 2 preto
    std::function<void(const std::string&)> dfs = [&](const std::string& u) {
        color[u] = 1;
        for (const auto* e : out[u]) {
            int c = color[e->targetNodeId];
            if (c == 1) loops.insert(e->id);          // aresta de retorno
            else if (c == 0) dfs(e->targetNodeId);
        }
        color[u] = 2;
    };
    for (const auto& id : ids) if (incoming[id] == 0 && color[id] == 0) dfs(id);
    for (const auto& id : ids) if (color[id] == 0) dfs(id);
    return loops;
}

const char* kStandardIncludes =
    "#include <taskflow/taskflow.hpp>\n"
    "#include <algorithm>\n"
    "#include <chrono>\n"
    "#include <cstdlib>\n"
    "#include <filesystem>\n"
    "#include <fstream>\n"
    "#include <iostream>\n"
    "#include <memory>\n"
    "#include <mutex>\n"
    "#include <queue>\n"
    "#include <random>\n"
    "#include <regex>\n"
    "#include <sstream>\n"
    "#include <stdexcept>\n"
    "#include <string>\n"
    "#include <syncstream>\n"
    "#include <unordered_map>\n"
    "#include <vector>\n";

const json& objectOrEmpty(const json& j, const char* key) {
    static const json empty = json::object();
    if (j.is_object() && j.contains(key) && j[key].is_object()) return j[key];
    return empty;
}

// Secao efetiva: padrao global; se o no nao herda, sobrepoe com os campos do no.
json effectiveSection(const json& globalDefaults, const json& nodeSettings, const char* inheritKey, const char* section) {
    json eff = objectOrEmpty(globalDefaults, section);
    if (nodeSettings.is_object()) {
        bool inherit = true;
        if (nodeSettings.contains(inheritKey) && nodeSettings[inheritKey].is_boolean()) inherit = nodeSettings[inheritKey].get<bool>();
        if (!inherit && nodeSettings.contains(section) && nodeSettings[section].is_object()) {
            for (auto it = nodeSettings[section].begin(); it != nodeSettings[section].end(); ++it) eff[it.key()] = it.value();
        }
    }
    return eff;
}

json effectiveMemory(const core::Graph& graph, const core::NodeData& node) {
    return effectiveSection(graph.getMetadata().globalDefaults, node.agentSettings, "inheritMemory", "memory");
}

bool memoryMeasurementOff(const core::Graph& graph);

std::string memoryModeOf(const json& memory) {
    if (memory.is_object()) {
        const std::string mode = memory.value("mode", std::string());
        if (mode == "off" || mode == "consult" || mode == "learn") return mode;
        if (!memory.value("enabled", false)) return "off";
        return memory.value("recordLessons", false) ? "learn" : "consult";
    }
    return "off";
}

std::string trimThemeText(const std::string& value) {
    const size_t first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    const size_t last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

// Mesma regra do TypeScript (MemoryConfig.ts): dobra acentos latinos comuns,
// mantem apenas a-z/0-9, separadores viram `_`, sem `_` nas pontas. Os dois
// lados precisam produzir o mesmo identificador.
std::string foldThemeAccents(const std::string& value) {
    static const struct { const char* from; const char* to; } replacements[] = {
        {"\xC3\xA1", "a"}, {"\xC3\xA0", "a"}, {"\xC3\xA2", "a"}, {"\xC3\xA3", "a"}, {"\xC3\xA4", "a"},
        {"\xC3\x81", "A"}, {"\xC3\x80", "A"}, {"\xC3\x82", "A"}, {"\xC3\x83", "A"}, {"\xC3\x84", "A"},
        {"\xC3\xA9", "e"}, {"\xC3\xA8", "e"}, {"\xC3\xAA", "e"}, {"\xC3\xAB", "e"},
        {"\xC3\x89", "E"}, {"\xC3\x88", "E"}, {"\xC3\x8A", "E"}, {"\xC3\x8B", "E"},
        {"\xC3\xAD", "i"}, {"\xC3\xAC", "i"}, {"\xC3\xAE", "i"}, {"\xC3\xAF", "i"},
        {"\xC3\x8D", "I"}, {"\xC3\x8C", "I"}, {"\xC3\x8E", "I"}, {"\xC3\x8F", "I"},
        {"\xC3\xB3", "o"}, {"\xC3\xB2", "o"}, {"\xC3\xB4", "o"}, {"\xC3\xB5", "o"}, {"\xC3\xB6", "o"},
        {"\xC3\x93", "O"}, {"\xC3\x92", "O"}, {"\xC3\x94", "O"}, {"\xC3\x95", "O"}, {"\xC3\x96", "O"},
        {"\xC3\xBA", "u"}, {"\xC3\xB9", "u"}, {"\xC3\xBB", "u"}, {"\xC3\xBC", "u"},
        {"\xC3\x9A", "U"}, {"\xC3\x99", "U"}, {"\xC3\x9B", "U"}, {"\xC3\x9C", "U"},
        {"\xC3\xA7", "c"}, {"\xC3\x87", "C"}, {"\xC3\xB1", "n"}, {"\xC3\x91", "N"},
    };
    std::string folded = value;
    for (const auto& replacement : replacements) {
        size_t pos = 0;
        while ((pos = folded.find(replacement.from, pos)) != std::string::npos) {
            folded.replace(pos, std::strlen(replacement.from), replacement.to);
            pos += std::strlen(replacement.to);
        }
    }
    return folded;
}

std::string memoryThemeIdentifier(const std::string& value) {
    const std::string folded = foldThemeAccents(value);
    std::string out;
    bool separator = false;
    for (unsigned char c : folded) {
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out.push_back(static_cast<char>(c));
            separator = false;
        } else if (!separator && !out.empty()) {
            out.push_back('_');
            separator = true;
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out;
}

std::string activeSkillNameOf(const core::NodeData& node) {
    const json& settings = node.agentSettings;
    if (!settings.is_object() || !settings.contains("skills") ||
        !settings["skills"].is_array()) {
        return "";
    }
    const std::string activeId = settings.value("activeSkillId", std::string());
    for (const auto& skill : settings["skills"]) {
        if (!skill.is_object()) continue;
        if (!activeId.empty() && skill.value("id", std::string()) != activeId) continue;
        std::string name = skill.value("name", std::string());
        if (name.empty()) name = skill.value("id", std::string());
        name = trimThemeText(name);
        if (!name.empty()) return name;
    }
    return "";
}

// Tema efetivo: explicito (ou domains[0] legado) -> skill ativa -> rotulo -> id.
std::string effectiveMemoryTheme(const core::NodeData& node, const json& memory) {
    if (memory.is_object()) {
        if (memory.contains("theme") && memory["theme"].is_string()) {
            const std::string theme = trimThemeText(memory["theme"].get<std::string>());
            if (!theme.empty()) return theme;
        }
        if (memory.contains("domains") && memory["domains"].is_array()) {
            for (const auto& domain : memory["domains"]) {
                if (!domain.is_string()) continue;
                const std::string theme = trimThemeText(domain.get<std::string>());
                if (!theme.empty()) return theme;
            }
        }
    }
    const std::string skill = memoryThemeIdentifier(activeSkillNameOf(node));
    if (!skill.empty()) return skill;
    const std::string label = memoryThemeIdentifier(node.label);
    if (!label.empty()) return label;
    return memoryThemeIdentifier(node.id);
}

json memoryThemesFor(const core::NodeData& node, const json& memory) {
    json themes = json::array();
    auto add = [&](const std::string& value) {
        const std::string theme = trimThemeText(value);
        if (theme.empty()) return;
        for (const auto& item : themes) {
            if (item.is_string() && item.get<std::string>() == theme) return;
        }
        themes.push_back(theme);
    };
    add(effectiveMemoryTheme(node, memory));
    if (memory.is_object() && memory.contains("readThemes") && memory["readThemes"].is_array()) {
        for (const auto& theme : memory["readThemes"]) {
            if (theme.is_string()) add(theme.get<std::string>());
        }
    }
    if (themes.empty() && memory.is_object() && memory.contains("domains") &&
        memory["domains"].is_array()) {
        for (const auto& theme : memory["domains"]) {
            if (theme.is_string()) add(theme.get<std::string>());
        }
    }
    return themes;
}

bool anyMemoryActive(const core::Graph& graph) {
    if (memoryMeasurementOff(graph)) return false;
    json global = objectOrEmpty(graph.getMetadata().globalDefaults, "memory");
    if (memoryModeOf(global) != "off") return true;
    for (const auto& pair : graph.getNodes()) {
        if (pair.second.type != core::TaskflowNodeType::Agent) continue;
        if (memoryModeOf(effectiveMemory(graph, pair.second)) != "off") return true;
    }
    return false;
}

bool anyMemoryLearns(const core::Graph& graph) {
    if (memoryMeasurementOff(graph)) return false;
    json global = objectOrEmpty(graph.getMetadata().globalDefaults, "memory");
    if (memoryModeOf(global) == "learn") return true;
    for (const auto& pair : graph.getNodes()) {
        if (pair.second.type != core::TaskflowNodeType::Agent) continue;
        if (memoryModeOf(effectiveMemory(graph, pair.second)) == "learn") return true;
    }
    return false;
}

json globalMemory(const core::Graph& graph) {
    return objectOrEmpty(graph.getMetadata().globalDefaults, "memory");
}

bool memoryMeasurementOff(const core::Graph& graph) {
    json global = globalMemory(graph);
    return global.value("measurementMode", std::string("normal")) == "memory_off";
}

bool hasValidationRules(const core::NodeData& node) {
    return node.validationRules.is_array() && !node.validationRules.empty();
}

// E1: depois de runAgent terminar sem excecao, avalia as regras de artefato do
// vertice e grava o veredito ligado ao episodio. Sem episodio (memoria
// desligada ou falha antes do registro) nao ha veredito. Falha ao gravar a
// validacao nunca derruba o pipeline.
std::string artifactValidationCode(const core::NodeData& node, const json& memory) {
    if (!hasValidationRules(node)) return "";
    const bool reinforce = memory.value("validatedReinforcement", false);
    const std::string nodeId = TaskflowGenerator::cppString(node.id);
    std::string code;
    code += "    {\n";
    code += "      try {\n";
    code += "        const auto arx_val = taskforge::rt::validateArtifacts("
            "taskforge::Json::parse(" + rawLiteral(node.validationRules.dump()) +
            "), arx_item_id);\n";
    code += "        if (arx_val.hasRules) {\n";
    code += "          const std::string arx_val_run = taskforge::rt::currentRunId(" + nodeId + ");\n";
    code += "          taskforge::memory::MemoryValidationRecord arx_val_record;\n";
    code += "          arx_val_record.runId = arx_val_run;\n";
    code += "          arx_val_record.nodeId = " + nodeId + ";\n";
    code += "          arx_val_record.episodeId = memory.episodeIdFor(projectId, arx_val_run, " +
            nodeId + ");\n";
    code += "          arx_val_record.validatorId = arx_val.validatorId;\n";
    code += "          arx_val_record.validatorVersion = arx_val.validatorVersion;\n";
    code += "          arx_val_record.ok = arx_val.ok;\n";
    code += "          arx_val_record.score = arx_val.score;\n";
    code += "          arx_val_record.reasonsJson = arx_val.reasonsJson;\n";
    code += "          arx_val_record.artifactHash = arx_val.artifactHash;\n";
    code += "          if (!arx_val_record.episodeId.empty()) {\n";
    code += "            memory.recordValidation(projectId, arx_val_record, " +
            std::string(reinforce ? "true" : "false") + ");\n";
    code += "          } else {\n";
    code += "            std::cerr << \"[MEMORIA] validacao sem episodio: \" << " + nodeId + " << \"\\n\";\n";
    code += "          }\n";
    code += "        }\n";
    code += "      } catch (const std::exception& arx_val_err) {\n";
    code += "        std::cerr << \"[MEMORIA] falha ao registrar validacao: \" << arx_val_err.what() << \"\\n\";\n";
    code += "      }\n";
    code += "    }\n";
    return code;
}

std::string cppStringList(const json& values) {
    std::string out = "std::vector<std::string>{";
    bool first = true;
    if (values.is_array()) {
        for (const auto& v : values) {
            if (!v.is_string()) continue;
            if (!first) out += ", ";
            out += TaskflowGenerator::cppString(v.get<std::string>());
            first = false;
        }
    }
    out += "}";
    return out;
}


std::string skillAssetPath(const std::string& nodeId) {
    return ".arestrix/skills/" + TaskflowGenerator::sanitizeIdentifier(nodeId) + ".md";
}

std::string subflowFunctionName(size_t index, const std::string& id, const std::string& prefix = "") {
    return "arx_subflow_" + prefix + std::to_string(index) + "_" + TaskflowGenerator::sanitizeIdentifier(id);
}

bool isSubflowTarget(const core::NodeData& node) {
    return node.type == core::TaskflowNodeType::Subflow || node.type == core::TaskflowNodeType::Module;
}

bool graphHasCallableSubflow(const core::Graph& graph) {
    for (const auto* edge : sortedEdges(graph)) {
        if (edge->kind != core::EdgeKind::Call) continue;
        auto it = graph.getNodes().find(edge->targetNodeId);
        if (it != graph.getNodes().end() && isSubflowTarget(it->second)) return true;
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------
// Agentes
// ---------------------------------------------------------------------------
json TaskflowGenerator::buildAgentSpec(const core::Graph& graph, const core::NodeData& node) {
    const json& defaults = graph.getMetadata().globalDefaults;
    const json& settings = node.agentSettings;

    json model = effectiveSection(defaults, settings, "inheritModel", "model");
    json sandbox = effectiveSection(defaults, settings, "inheritSandbox", "sandbox");
    json codeMode = effectiveSection(defaults, settings, "inheritCodeMode", "codeMode");

    json spec = json::object();
    spec["provider"] = model.value("provider", "deepseek");
    spec["model"] = model.value("model", "");
    if (model.contains("temperature") && model["temperature"].is_number()) spec["temperature"] = model["temperature"];
    spec["reasoningEffort"] = model.value("reasoningEffort", "");
    spec["promptTemplate"] = model.value("promptTemplate", "");

    std::string skillPath = model.value("skillPath", "");
    if (skillPath.empty()) {
        auto assets = collectSkillAssets(graph);
        if (assets.count(skillAssetPath(node.id))) skillPath = skillAssetPath(node.id);
    }
    spec["skillPath"] = skillPath;

    json memory = effectiveSection(defaults, settings, "inheritMemory", "memory");
    const bool forceMemoryOff = memoryMeasurementOff(graph);
    const std::string memoryMode = memoryModeOf(memory);
    const bool effectiveMemoryEnabled = memoryMode != "off" && !forceMemoryOff;
    spec["memoryEnabled"] = effectiveMemoryEnabled;
    spec["memoryMode"] = memoryMode;
    spec["memoryForceDisabled"] = forceMemoryOff;
    spec["memoryProjectId"] = graph.getMetadata().projectId;
    spec["memoryWriteEnabled"] = effectiveMemoryEnabled && memoryMode == "learn";
    // E1: quando ligado, finishHits so atualiza last_used e o veredito de
    // artefato passa a ser o unico caminho de reforco da utilidade.
    spec["memoryValidatedReinforcement"] = memory.value("validatedReinforcement", false);
    // E8: cache explicito do prefixo skill+brief no protocolo Anthropic.
    spec["memoryPromptCache"] = memory.value("promptCache", false);
    spec["memoryPrefixEpochs"] = memory.value("prefixEpochs", json(false));
    // E12: fontes declaradas e ingestao de arquivos lidos.
    json sourceConfig = memory.value("sources", json::object());
    bool sourcesEnabled = false;
    if (sourceConfig.is_boolean()) sourcesEnabled = sourceConfig.get<bool>();
    else if (sourceConfig.is_object()) sourcesEnabled = sourceConfig.value("enabled", false);
    spec["memorySources"] = effectiveMemoryEnabled && sourcesEnabled;
    json sourcePaths = json::array();
    if (sourceConfig.is_object() && sourceConfig.contains("paths") &&
        sourceConfig["paths"].is_array()) {
        for (const auto& path : sourceConfig["paths"]) {
            if (path.is_string() && !path.get<std::string>().empty()) sourcePaths.push_back(path);
        }
    }
    spec["memorySourcePaths"] = sourcePaths;
    spec["memorySourceMaxFileBytes"] = static_cast<long long>(std::max(
        1024, std::min(16 * 1024 * 1024, sourceConfig.is_object()
            ? sourceConfig.value("maxFileBytes", 524288) : 524288)));
    spec["memorySourceMaxFiles"] = static_cast<long long>(std::max(
        1, std::min(5000, sourceConfig.is_object()
            ? sourceConfig.value("maxFiles", 2000) : 2000)));
    const json memoryDomains = memoryThemesFor(node, memory);
    if (!memoryDomains.empty()) spec["memoryDomains"] = memoryDomains;
    else if (effectiveMemoryEnabled) spec["memoryDomains"] = json::array({node.id});
    std::string memoryTaskType = memory.value("taskType", std::string());
    if (memoryTaskType.empty()) memoryTaskType = node.id;
    spec["memoryTaskType"] = memoryTaskType;
    // Porteiro de politica da memoria (off|shadow|enforce). O provedor/modelo
    // do gate e configuracao; trocar Jev por local/API nao muda o runtime.
    spec["memoryGate"] = memory.value("gate", json::object());
    std::string gateRequiredPattern;
    if (node.validationRules.is_array()) {
        for (const auto& rule : node.validationRules) {
            if (rule.is_object() && rule.contains("contentPattern") &&
                rule["contentPattern"].is_string()) {
                gateRequiredPattern = rule["contentPattern"].get<std::string>();
                if (!gateRequiredPattern.empty()) break;
            }
        }
    }
    spec["memoryGateRequiredPattern"] = gateRequiredPattern;
    spec["memoryLocalOnly"] = memory.value("localOnly", false);
    spec["memoryMaxLessonsPerRun"] = std::max(1, std::min(500, memory.value("maxLessonsPerRun", 20)));
    spec["memoryMaxLessonChars"] = std::max(100, std::min(20000, memory.value("maxLessonChars", 4000)));
    // Compactacao do historico com a memoria existente. Desligada por padrao;
    // aceita booleano ou objeto {enabled, keepRecentMessages, minChars,
    // maxSummaryChars, maxSummaryTokens, maxItems}.
    const json compaction = memory.value("contextCompaction", json(false));
    bool compactionEnabled = false;
    json compactionOptions = json::object();
    if (compaction.is_boolean()) {
        compactionEnabled = compaction.get<bool>();
    } else if (compaction.is_object()) {
        compactionEnabled = compaction.value("enabled", false);
        compactionOptions = compaction;
    }
    spec["memoryContextCompaction"] = effectiveMemoryEnabled && compactionEnabled;
    spec["memoryCompactionKeepRecent"] = static_cast<long long>(std::max(
        1, std::min(50, compactionOptions.value("keepRecentMessages", 6))));
    spec["memoryCompactionMinChars"] = static_cast<long long>(std::max(
        0, std::min(1000000, compactionOptions.value("minChars", 4000))));
    spec["memoryCompactionMaxChars"] = static_cast<long long>(std::max(
        64, std::min(100000, compactionOptions.value("maxSummaryChars", 2000))));
    spec["memoryCompactionMaxTokens"] = static_cast<long long>(std::max(
        16, std::min(100000, compactionOptions.value("maxSummaryTokens", 500))));
    spec["memoryCompactionMaxItems"] = static_cast<long long>(std::max(
        1, std::min(100, compactionOptions.value("maxItems", 16))));
    json routing = defaults.value("routing", json::object());
    if (memory.value("localOnly", false)) routing["localOnly"] = true;
    spec["routing"] = routing;

    json tools = json::array();
    if (codeMode.contains("allowedTools") && codeMode["allowedTools"].is_array()) tools = codeMode["allowedTools"];
    if (effectiveMemoryEnabled) {
        auto addTool = [&](const std::string& name) {
            for (const auto& tool : tools) if (tool.is_string() && tool.get<std::string>() == name) return;
            tools.push_back(name);
        };
        addTool("memory_search");
        addTool("memory_state_get");
        addTool("memory_state_list");
        addTool("memory_state_history");
        if (memoryMode == "learn") {
            addTool("memory_propose_lesson");
            addTool("memory_state_set");
        }
    }
    spec["tools"] = tools;

    // Ferramentas MCP: servidores (ids em .workspace/mcps) e, opcionalmente, quais ferramentas deles sao permitidas.
    json mcpSpec = json::object();
    mcpSpec["servers"] = codeMode.contains("mcpServers") && codeMode["mcpServers"].is_array() ? codeMode["mcpServers"] : json::array();
    mcpSpec["allowedTools"] = codeMode.contains("allowedMcpTools") && codeMode["allowedMcpTools"].is_array() ? codeMode["allowedMcpTools"] : json::array();
    if (!mcpSpec["servers"].empty()) spec["mcp"] = mcpSpec;

    json sb = json::object();
    sb["isolationLevel"] = sandbox.value("isolationLevel", "container");
    sb["network"] = sandbox.value("network", "egress_llm_only");
    sb["maxMemoryMB"] = sandbox.value("maxMemoryMB", 512);
    sb["timeoutSeconds"] = sandbox.value("timeoutSeconds", 300);
    sb["readOnlyMounts"] = sandbox.contains("readOnlyMounts") ? sandbox["readOnlyMounts"] : json::array();
    sb["readWriteMounts"] = sandbox.contains("readWriteMounts") ? sandbox["readWriteMounts"] : json::array();
    sb["allowFallbackToHost"] = sandbox.value("allowFallbackToHost", false);
    spec["sandbox"] = sb;

    // Compactacao de contexto (observacoes de ferramenta): desligada por padrao no runtime.
    // A heranca segue a mesma regra das outras secoes (inheritCompression).
    spec["compression"] = effectiveSection(defaults, settings, "inheritCompression", "compression");
    return spec;
}

json TaskflowGenerator::buildInteractionSpec(const core::Graph& graph, const core::NodeData& node) {
    json spec = node.interactionSettings.is_object() ? node.interactionSettings : json::object();
    const json model = objectOrEmpty(graph.getMetadata().globalDefaults, "model");
    json generator = objectOrEmpty(spec, "generator");
    if (spec.value("schemaSource", std::string("static")) == "vertex") {
        if (generator.value("provider", std::string()).empty()) {
            generator["provider"] = model.value("provider", std::string("deepseek"));
        }
        if (generator.value("model", std::string()).empty()) {
            generator["model"] = model.value("model", std::string());
        }
        if (!generator.contains("temperature") && model.contains("temperature") && model["temperature"].is_number()) {
            generator["temperature"] = model["temperature"];
        }
        if (!generator.contains("fallback")) generator["fallback"] = "fail";
    }
    spec["generator"] = generator;
    return spec;
}

std::map<std::string, std::string> TaskflowGenerator::collectSkillAssets(const core::Graph& graph) {
    std::map<std::string, std::string> assets;
    for (const auto& p : graph.getNodes()) {
        const auto& node = p.second;
        if (node.type == core::TaskflowNodeType::Agent) {
            const json& s = node.agentSettings;
            if (s.is_object() && s.contains("skills") && s["skills"].is_array()) {
                std::string activeId = s.value("activeSkillId", "");
                for (const auto& skill : s["skills"]) {
                    if (!skill.is_object()) continue;
                    if (!activeId.empty() && skill.value("id", "") != activeId) continue;
                    std::string md = skill.value("markdownContent", "");
                    if (md.empty()) md = skill.value("systemPrompt", "");
                    if (!md.empty()) {
                        assets[skillAssetPath(node.id)] = md;
                        break;
                    }
                }
            }
        }
        if (node.childGraph.is_object() && node.childGraph.contains("nodes")) {
            try {
                core::Graph child;
                child.fromJson(node.childGraph);
                auto nested = collectSkillAssets(child);
                assets.insert(nested.begin(), nested.end());
            } catch (...) {
                // O compilador reporta o childGraph invalido ao gerar o subflow.
            }
        }
    }
    return assets;
}

// ---------------------------------------------------------------------------
// Pipeline simples
// ---------------------------------------------------------------------------
std::string TaskflowGenerator::generateSource(const core::Graph& graph, const std::string& inputContextExpr,
                                              const std::string& subflowPrefix) {
    const auto& meta = graph.getMetadata();
    const auto& nodes = graph.getNodes();
    const auto ids = sortedNodeIds(graph);
    const auto names = buildVarNames(ids);
    const auto loopEdges = computeLoopEdges(graph, ids);
    const auto edges = sortedEdges(graph);

    // Grafo de chamadas (fechado): arestas "call" nao entram no fluxo. O gerador emite um
    // registro de callables e a tabela de alvos de cada chamador para o runtime.
    std::map<std::string, std::vector<const core::EdgeData*>> callsFrom;
    std::set<std::string> callTargets;
    for (const auto* e : edges) {
        if (e->kind != core::EdgeKind::Call) continue;
        if (!nodes.count(e->sourceNodeId) || !nodes.count(e->targetNodeId)) {
            throw std::runtime_error("Aresta de chamada aponta para vertice inexistente: " + e->id);
        }
        const auto& src = nodes.at(e->sourceNodeId);
        const auto& dst = nodes.at(e->targetNodeId);
        if (src.type != core::TaskflowNodeType::Agent && src.type != core::TaskflowNodeType::Call) {
            throw std::runtime_error("Aresta de chamada deve sair de um vertice Agent ou Call: " + e->sourceNodeId);
        }
        if (dst.type != core::TaskflowNodeType::Agent && dst.type != core::TaskflowNodeType::Interaction &&
            !isSubflowTarget(dst)) {
            throw std::runtime_error("Destino de chamada nao suportado (use Agent, Interaction ou Subflow): " + e->targetNodeId);
        }
        if (isSubflowTarget(dst) &&
            (!dst.childGraph.is_object() || !dst.childGraph.contains("nodes") || !dst.childGraph["nodes"].is_array())) {
            throw std::runtime_error("Subflow chamavel sem childGraph: " + e->targetNodeId);
        }
        if (e->callSettings.maxCalls < 1) {
            throw std::runtime_error("maxCalls deve ser >= 1 na chamada " + e->sourceNodeId + " -> " + e->targetNodeId);
        }
        callsFrom[e->sourceNodeId].push_back(e);
        callTargets.insert(e->targetNodeId);
    }
    // Vertice Call: exatamente uma aresta de chamada de saida (o alvo do fluxo).
    for (const auto& pair : nodes) {
        if (pair.second.type != core::TaskflowNodeType::Call) continue;
        auto it = callsFrom.find(pair.first);
        if (it == callsFrom.end() || it->second.size() != 1) {
            throw std::runtime_error("Vertice Call '" + pair.first + "' precisa de exatamente uma aresta de chamada.");
        }
    }

    // v1: o alvo de uma chamada nao participa do fluxo (evita execucao dupla silenciosa).
    for (const auto& target : callTargets) {
        for (const auto* e : edges) {
            if (e->kind == core::EdgeKind::Call) continue;
            if (e->sourceNodeId == target || e->targetNodeId == target) {
                throw std::runtime_error("Vertice chamavel tambem participa do fluxo: " + target);
            }
        }
    }

    auto callEdgesJson = [&nodes](const std::vector<const core::EdgeData*>& list) {
        json out = json::array();
        for (const auto* e : list) {
            const auto& targetNode = nodes.at(e->targetNodeId);
            const std::string kind = targetNode.type == core::TaskflowNodeType::Interaction
                                         ? "interaction"
                                         : (isSubflowTarget(targetNode) ? "subflow" : "agent");
            out.push_back(json{
                {"target", e->targetNodeId},
                {"label", targetNode.label.empty() ? targetNode.id : targetNode.label},
                {"kind", kind},
                {"maxCalls", e->callSettings.maxCalls},
                {"timeoutSeconds", e->callSettings.timeoutSeconds},
                {"onError", e->callSettings.onError},
                {"description", e->callSettings.description},
                {"notify", e->callSettings.notify},
                {"allowAsync", e->callSettings.allowAsync}
            });
        }
        return out;
    };

    json callers = json::object();
    for (const auto& pair : callsFrom) callers[pair.first] = callEdgesJson(pair.second);

    json registry = json::object();
    for (const auto& target : callTargets) {
        const auto& node = nodes.at(target);
        json entry = json::object();
        entry["label"] = node.label.empty() ? node.id : node.label;
        if (node.type == core::TaskflowNodeType::Interaction) {
            entry["kind"] = "interaction";
            entry["spec"] = buildInteractionSpec(graph, node);
        } else if (isSubflowTarget(node)) {
            entry["kind"] = "subflow";
            entry["spec"] = json::object();
        } else {
            entry["kind"] = "agent";
            entry["spec"] = buildAgentSpec(graph, node);
        }
        auto it = callsFrom.find(target);
        entry["calls"] = it == callsFrom.end() ? json::array() : callEdgesJson(it->second);
        registry[target] = entry;
    }

    // Seccoes criticas: uma chave estavel por no (criticalSectionId) e um
    // semaforo por chave. A concorrencia vem de parameters.maxConcurrency.
    // Antes existia um unico critical_sec(1) global, o que anulava a distincao
    // entre recursos compartilhados independentes.
    bool hasCuda = false;
    std::map<std::string, int> criticalConcurrency;
    for (const auto& pair : nodes) {
        const auto& node = pair.second;
        if (node.type == core::TaskflowNodeType::Cuda) hasCuda = true;
        if (node.type != core::TaskflowNodeType::Critical) continue;
        const std::string key = node.criticalSectionId.empty() ? "default" : node.criticalSectionId;
        int concurrency = 1;
        auto param = node.parameters.find("maxConcurrency");
        if (param != node.parameters.end() && param->second.is_number_integer()) {
            concurrency = param->second.get<int>();
        }
        concurrency = std::max(1, std::min(64, concurrency));
        auto found = criticalConcurrency.find(key);
        if (found == criticalConcurrency.end()) {
            criticalConcurrency[key] = concurrency;
        } else {
            found->second = std::max(found->second, concurrency);
        }
    }
    std::map<std::string, std::string> criticalVars;
    int criticalIndex = 0;
    for (const auto& entry : criticalConcurrency) {
        criticalVars[entry.first] = "critical_sec_" + sanitizeIdentifier(entry.first) + "_" +
                                    std::to_string(criticalIndex++);
    }

    std::vector<std::string> subflowTargets;
    for (const auto& target : callTargets) {
        if (isSubflowTarget(nodes.at(target))) subflowTargets.push_back(target);
    }

    std::string code = "// ============================================================================\n";
    code += "// Gerado automaticamente por Arestrix - Visual Taskflow IDE\n";
    code += "// Pipeline: " + commentSafe(meta.graphName) + "\n";
    code += "// Descricao: " + commentSafe(meta.description) + "\n";
    code += "// Padrao C++: " + commentSafe(meta.targetStandard) + "\n";
    code += "// ============================================================================\n\n";

    code += kStandardIncludes;
    if (hasCuda) code += "#include <taskflow/cuda/cudaflow.hpp>\n";
    code += "#include \"rt/Runtime.hpp\"\n";
    if (!subflowTargets.empty()) code += "#include \"rt/CallGraph.hpp\"\n";
    code += "#include \"memory/MemoryService.hpp\"\n";
    code += "#include \"rt/MemoryFailure.hpp\"\n";
    for (const auto& pair : nodes) {
        if (hasValidationRules(pair.second)) {
            code += "#include \"rt/ArtifactValidation.hpp\"\n";
            break;
        }
    }
    code += "\n";

    code += "struct AgentContext {\n";
    code += "  std::string pipeline_name = " + cppString(meta.graphName) + ";\n";
    code += "  uint64_t tick_count = 0;\n";
    code += "  bool abort_requested = false;\n\n";
    code += "  std::queue<std::string> task_queue;\n";
    code += "  std::mutex queue_mutex;\n\n";
    code += "  std::unordered_map<std::string, std::string> persistent_store;\n";
    code += "  std::mutex db_mutex;\n\n";
    code += "  double last_confidence_score = 0.0;\n";
    code += "  int retry_counter = 0;\n";
    code += "};\n\n";

    // Registro de chamadas fechado. O runtime consulta estes mapas para saber quais alvos
    // cada agente pode invocar e com quais limites; nao vira dependencia de Taskflow.
    if (!callTargets.empty()) {
        code += "[[maybe_unused]] static const char* arx_callables = " + rawLiteral(registry.dump()) + ";\n";
        code += "[[maybe_unused]] static const char* arx_callers = " + rawLiteral(callers.dump()) + ";\n\n";
    }
    for (size_t i = 0; i < subflowTargets.size(); ++i) {
        code += "extern \"C\" const char* " + subflowFunctionName(i, subflowTargets[i], subflowPrefix) + "_run(const char*);\n";
    }
    if (!subflowTargets.empty()) code += "\n";

    code += "int main(int argc, char* argv[]) {\n";
    code += "  (void)argc; (void)argv;\n";
    code += "  taskforge::rt::init();\n";
    code += "  const std::string projectId = " + cppString(meta.projectId.empty() ? "default" : meta.projectId) + ";\n";
    code += "  auto& memory = taskforge::memory::MemoryService::getInstance();\n";
    code += "  const char* arx_ab_arm_env = std::getenv(\"ARESTRIX_AB_ARM\");\n";
    code += "  const bool arx_ab_on = arx_ab_arm_env && std::string(arx_ab_arm_env) == \"on\";\n";
    code += "  const bool arx_mem_readonly = arx_ab_on || std::getenv(\"ARESTRIX_MEMORY_READONLY\") != nullptr;\n";
    code += "  const bool arx_mem_disabled = std::getenv(\"ARESTRIX_MEMORY_DISABLE\") != nullptr;\n";
    code += "  const bool arx_mem_active = " + std::string(anyMemoryActive(graph) ? "true" : "false") + " && !arx_mem_disabled;\n";
    code += "  const bool arx_mem_learns = " + std::string(anyMemoryLearns(graph) ? "true" : "false") + " && !arx_mem_disabled && !arx_ab_on && !arx_mem_readonly;\n";
    code += "  const char* arx_memory_root_env = std::getenv(\"ARESTRIX_PROJECT_ROOT\");\n";
    code += "  const std::string arx_memory_root = (arx_memory_root_env && *arx_memory_root_env)\n";
    code += "      ? std::string(arx_memory_root_env) : std::string(\".\");\n";
    code += "  const char* arx_mem_db_env = std::getenv(\"ARESTRIX_MEMORY_DB\");\n";
    code += "  const std::string arx_mem_db = (arx_mem_db_env && *arx_mem_db_env)\n";
    code += "      ? std::string(arx_mem_db_env)\n";
    code += "      : (std::filesystem::path(arx_memory_root) / \".arestrix\" / \"memory\" / \"memory.db\").string();\n";
    code += "  [[maybe_unused]] const std::string arx_item_id = taskforge::rt::currentItemId(\"pipeline\");\n";
    code += "  const bool arx_mem_has_db = std::filesystem::exists(arx_mem_db);\n";
    code += "  const bool arx_mem_persistent = arx_mem_active && (arx_mem_learns || arx_mem_has_db);\n";
    code += "  if (arx_mem_active) {\n";
    code += "    if (!memory.configure(projectId, arx_mem_persistent, arx_mem_persistent ? arx_mem_db : std::string(), arx_mem_readonly)) {\n";
    code += "      std::cerr << \"[MEMORIA] nao foi possivel abrir o banco do projeto\\n\";\n";
    code += "    }\n";
    code += "  }\n";
    code += "  const char* arx_telemetry_db_env = std::getenv(\"ARESTRIX_TELEMETRY_DB\");\n";
    code += "  const std::string arx_telemetry_db = (arx_telemetry_db_env && *arx_telemetry_db_env)\n";
    code += "      ? std::string(arx_telemetry_db_env)\n";
    code += "      : (std::filesystem::path(arx_memory_root) / \".arestrix\" / \"telemetry\" / \"telemetry.db\").string();\n";
    code += "  memory.configureTelemetry(projectId, arx_telemetry_db);\n";
    code += "  if (arx_mem_active) {\n";
    {
        const json embedding = globalMemory(graph);
        code += "  taskforge::memory::EmbeddingConfig arx_embedding_config;\n";
        code += "  arx_embedding_config.enabled = " +
                std::string(embedding.value("embeddingEnabled", false) ? "true" : "false") + ";\n";
        code += "  arx_embedding_config.provider = " +
                cppString(embedding.value("embeddingProvider", std::string("local"))) + ";\n";
        code += "  arx_embedding_config.model = " +
                cppString(embedding.value("embeddingModel", std::string("embeddinggemma-2"))) + ";\n";
        code += "  arx_embedding_config.baseUrl = " +
                cppString(embedding.value("embeddingBaseUrl", std::string())) + ";\n";
        code += "  arx_embedding_config.timeoutSeconds = " +
                std::to_string(std::max(1, std::min(600, embedding.value("embeddingTimeoutSeconds", 60)))) + ";\n";
        code += "  arx_embedding_config.batchSize = " +
                std::to_string(std::max(1, std::min(128, embedding.value("embeddingBatchSize", 8)))) + ";\n";
        code += "  arx_embedding_config.maxChars = " +
                std::to_string(std::max(64, std::min(32000, embedding.value("embeddingMaxChars", 8000)))) + ";\n";
        code += "  arx_embedding_config.dim = " +
                std::to_string(std::max(0, std::min(8192, embedding.value("embeddingDimensions", 768)))) + ";\n";
        code += "  arx_embedding_config.revision = " +
                cppString(embedding.value("embeddingRevision", std::string())) + ";\n";
        code += "  arx_embedding_config.truncateDim = " +
                std::to_string(std::max(0, std::min(8192, embedding.value("embeddingTruncateDim", 0)))) + ";\n";
        code += "  memory.configureEmbeddings(projectId, arx_embedding_config);\n";
    }
    {
        const json memorySettings = globalMemory(graph);
        code += "  memory.configurePathServing(projectId, taskforge::memory::pathServingConfigFromJson("
                "taskforge::Json::parse(" +
                rawLiteral(memorySettings.dump()) + ")));\n";
        code += "  memory.configureTraversal(projectId, taskforge::memory::traversalConfigFromJson("
                "taskforge::Json::parse(" +
                rawLiteral(memorySettings.dump()) + ")));\n";
        code += "  memory.configureUtility(projectId, taskforge::Json::parse(" +
                rawLiteral(memorySettings.dump()) + "));\n";
        code += "  memory.configureCreditAudit(projectId, taskforge::Json::parse(" +
                rawLiteral(memorySettings.dump()) + "));\n";
        code += "  if (!arx_mem_readonly) memory.configureMaintenance(projectId, taskforge::memory::maintenanceConfigFromJson("
                "taskforge::Json::parse(" +
                rawLiteral(memorySettings.dump()) + ")));\n";
    }
    code += "  }\n";
    code += "  auto arx_mem_flush = [&]() {\n";
    code += "    if (arx_mem_active && !arx_mem_persistent && !arx_mem_readonly) memory.clearSession(projectId);\n";
    code += "  };\n";
    // E3: indexa pendencias fora do caminho de busca, no fim da execucao.
    // Orcamento padrao: 10 s ou 64 objetos; falha do provider nunca derruba o pipeline.
    code += "  auto arx_mem_index = [&]() {\n";
    code += "    if (!arx_mem_active || !arx_mem_persistent || arx_mem_readonly) return;\n";
    code += "    try { memory.indexPending(projectId, 10000, 64); }\n";
    code += "    catch (const std::exception& arx_idx_err) {\n";
    code += "      std::cerr << \"[MEMORIA] indexacao pos-execucao ignorada: \" << arx_idx_err.what() << \"\\n\";\n";
    code += "    }\n";
    code += "  };\n";
    code += "  try {\n";
    code += "  std::osyncstream(std::cout) << \">>> Iniciando pipeline Taskflow: \" << " + cppString(meta.graphName) + " << \"...\\n\";\n\n";
    code += "  AgentContext ctx;\n";
    code += "  tf::Executor executor;\n";
    code += "  tf::Taskflow taskflow(" + cppString(meta.graphName) + ");\n\n";
    if (!callTargets.empty()) {
        code += "  taskforge::rt::setCallRegistry(arx_callables, arx_callers);\n\n";
    }
    for (size_t i = 0; i < subflowTargets.size(); ++i) {
        const std::string fn = subflowFunctionName(i, subflowTargets[i], subflowPrefix);
        code += "  taskforge::rt::registerSubflow(" + cppString(subflowTargets[i]) + ", [](const std::string& input) {\n";
        code += "    const char* result = " + fn + "_run(input.c_str());\n";
        code += "    if (!result) throw std::runtime_error(\"Subflow falhou.\");\n";
        code += "    return std::string(result);\n";
        code += "  });\n";
    }
    if (!subflowTargets.empty()) code += "\n";
    for (const auto& entry : criticalConcurrency) {
        code += "  tf::Semaphore " + criticalVars.at(entry.first) + "(" +
                std::to_string(entry.second) + ");\n";
    }
    if (!criticalConcurrency.empty()) code += "\n";

    code += "  auto task_bootstrap = taskflow.emplace([&ctx]() {\n";
    code += "    std::osyncstream(std::cout) << \">>> [Pipeline \" << ctx.pipeline_name << \"] Ambiente ativado.\\n\";\n";
    code += "  }).name(\"Pipeline_Bootstrap\");\n\n";

    // --- Tarefas ---------------------------------------------------------------------------
    // arx_item_id e declarado no main e usado pelo buildBrief dentro das tarefas;
    // sem captura explicita o codigo gerado nao compila em MSVC nem em GCC.
    const std::string lambdaCapture = inputContextExpr.empty()
        ? "[&ctx, &memory, &projectId, &arx_item_id]"
        : "[&ctx, &memory, &projectId, &arx_item_id, &arx_subflow_input]";
    for (const auto& id : ids) {
        if (callTargets.count(id)) continue;   // chamavel puro: nao vira task de fluxo
        const auto& node = nodes.at(id);
        const std::string& var = names.at(id);
        std::string label = node.label.empty() ? node.id : node.label;
        std::string scope = "    taskforge::rt::NodeScope arx_scope(" + cppString(node.id) + ", " + cppString(label) + ");\n";

        std::string body;
        std::string lambdaHead = lambdaCapture + "()";
        if (node.type == core::TaskflowNodeType::Condition) {
            lambdaHead = lambdaCapture + "() -> int";
            body = node.customLambdaBody.empty() ? "return 0;" : node.customLambdaBody;
        } else if (node.type == core::TaskflowNodeType::Switch) {
            // Switch: o corpo devolve o indice do caso (0..N-1). Fora do intervalo cai no ultimo
            // caso ("default"), nunca encerra o fluxo em silencio como uma condition faria.
            const int caseCount = static_cast<int>(node.outputs.size());
            std::string selector = node.customLambdaBody.empty() ? "return " + std::to_string(std::max(0, caseCount - 1)) + ";"
                                                                 : node.customLambdaBody;
            // Sem codigo: o runtime decide por palavras no texto ou perguntando a um modelo de IA.
            const json& ss = node.switchSettings;
            const std::string switchMode = ss.is_object() ? ss.value("mode", std::string("code")) : std::string("code");
            if (switchMode == "rules" || switchMode == "model") {
                json spec = json::object();
                spec["mode"] = switchMode;
                json labels = json::array();
                for (const auto& port : node.outputs) labels.push_back(port.name);
                spec["labels"] = labels;

                json rules = json::array();   // um item por caso, sem o default
                const json& ruleMap = ss["rules"];
                for (size_t pi = 0; pi + 1 < node.outputs.size(); ++pi) {
                    json kws = json::array();
                    std::string raw = ruleMap.is_object() ? ruleMap.value(node.outputs[pi].id, std::string()) : std::string();
                    std::string cur;
                    auto flush = [&]() {
                        size_t a = cur.find_first_not_of(" \t\r");
                        size_t b = cur.find_last_not_of(" \t\r");
                        if (a != std::string::npos) kws.push_back(cur.substr(a, b - a + 1));
                        cur.clear();
                    };
                    for (char c : raw) { if (c == ',' || c == ';' || c == '\n') flush(); else cur += c; }
                    flush();
                    rules.push_back(kws);
                }
                spec["rules"] = rules;
                spec["instruction"] = ss.value("instruction", std::string());

                json source = json::object();
                const json& srcCfg = ss["source"];
                source["kind"] = srcCfg.is_object() ? srcCfg.value("kind", std::string("previous")) : std::string("previous");
                source["path"] = srcCfg.is_object() ? srcCfg.value("path", std::string()) : std::string();
                json from = json::array();
                for (const auto* e : edges) if (e->targetNodeId == id) from.push_back(e->sourceNodeId);
                source["from"] = from;
                spec["source"] = source;

                if (switchMode == "model") {
                    json agentSpec = buildAgentSpec(graph, node);
                    spec["provider"] = agentSpec.value("provider", std::string("deepseek"));
                    spec["model"] = agentSpec.value("model", std::string());
                    if (agentSpec.contains("temperature")) spec["temperature"] = agentSpec["temperature"];
                }
                selector = "return taskforge::rt::decideCase(" + cppString(node.id) + ", " + cppString(label) + ",\n    " +
                           rawLiteral(spec.dump()) + ");";
            }
            lambdaHead = lambdaCapture + "() -> int";
            body = "auto arx_select = [&]() -> int {\n" + indent(selector, 4) + "\n};\n" +
                   "const int arx_cases = " + std::to_string(caseCount) + ";\n" +
                   "int arx_case = arx_select();\n" +
                   "if (arx_case < 0 || arx_case >= arx_cases) arx_case = arx_cases - 1;   // default\n" +
                   "return arx_case;";
        } else if (node.type == core::TaskflowNodeType::Mcp && node.customLambdaBody.empty()) {
            // Vertice MCP: uma chamada de ferramenta pelo cliente MCP nativo (sessao persistente), sem codigo do usuario.
            const json& ms = node.mcpSettings;
            json spec = json::object();
            spec["server"] = ms.is_object() ? ms.value("server", std::string()) : std::string();
            spec["tool"] = ms.is_object() ? ms.value("tool", std::string()) : std::string();
            spec["arguments"] = (ms.is_object() && ms["arguments"].is_object()) ? ms["arguments"] : json::object();
            json source = json::object();
            const json& srcCfg = ms["source"];
            source["kind"] = srcCfg.is_object() ? srcCfg.value("kind", std::string("none")) : std::string("none");
            source["path"] = srcCfg.is_object() ? srcCfg.value("path", std::string()) : std::string();
            json from = json::array();
            for (const auto* e : edges) if (e->targetNodeId == id) from.push_back(e->sourceNodeId);
            source["from"] = from;
            spec["source"] = source;
            json output = json::object();
            output["file"] = (ms.is_object() && ms["output"].is_object()) ? ms["output"].value("file", std::string()) : std::string();
            spec["output"] = output;
            body = "taskforge::rt::callMcpTool(" + cppString(node.id) + ", " + cppString(label) + ",\n    " +
                   rawLiteral(spec.dump()) + ");";
        } else if (node.type == core::TaskflowNodeType::Cuda) {
            body = node.customLambdaBody.empty()
                ? "// Taskflow 4.1+ Native CUDA Graph (tf::cudaGraph / tf::cudaGraphExec)\n"
                  "tf::cudaGraph cg;\n"
                  "tf::cudaGraphExec exec(cg);\n"
                  "tf::cudaStream stream;\n"
                  "stream.run(exec);\n"
                  "stream.synchronize();\n"
                  "std::osyncstream(std::cout) << \"[CUDA] Grafo GPU executado.\\n\";"
                : node.customLambdaBody;
        } else if (node.type == core::TaskflowNodeType::Fork || node.type == core::TaskflowNodeType::Join) {
            // Fork: despachante (suas arestas de saida iniciam ramos paralelos no executor).
            // Join: barreira (so executa depois que todos os predecessores terminam, garantido por precede()).
            const bool isFork = node.type == core::TaskflowNodeType::Fork;
            size_t branches = 0;
            for (const auto* e : edges) {
                if (!e || e->isFeedbackLoop) continue;
                if (isFork ? (e->sourceNodeId == node.id) : (e->targetNodeId == node.id)) ++branches;
            }
            body = node.customLambdaBody;
            if (body.empty()) {
                body = isFork
                    ? "std::osyncstream(std::cout) << \"[Fork: " + label + "] Disparando " + std::to_string(branches) + " ramos paralelos.\\n\";"
                    : "std::osyncstream(std::cout) << \"[Join: " + label + "] Barreira liberada: " + std::to_string(branches) + " ramos sincronizados.\\n\";";
            }
        } else if (node.type == core::TaskflowNodeType::Subflow || node.type == core::TaskflowNodeType::Module) {
            lambdaHead = lambdaCapture + "(tf::Subflow& sf)";
            body = node.customLambdaBody.empty() ? "(void)sf; // subflow hierarquico" : node.customLambdaBody;
        } else if (node.type == core::TaskflowNodeType::Agent && node.customLambdaBody.empty()) {
            json mem = effectiveMemory(graph, node);
            const std::string memMode = memoryModeOf(mem);
            const bool memEnabled = memMode != "off" && !memoryMeasurementOff(graph);
            const bool memLearns = memMode == "learn";
            if (memEnabled) {
                json domains = memoryThemesFor(node, mem);
                if (domains.empty()) domains.push_back(node.id);
                std::string memoryTaskType = mem.value("taskType", std::string());
                if (memoryTaskType.empty()) memoryTaskType = node.id;
                const int budget = mem.value("contextBudgetTokens", 800);
                const std::string memoryIntent = buildAgentSpec(graph, node).value("promptTemplate", std::string());
                body = "    taskforge::memory::MemoryBriefInfo arx_brief_info;\n";
                body += "    std::string arx_mem_ctx;\n";
                body += "    if (std::getenv(\"ARESTRIX_MEMORY_DISABLE\") == nullptr) {\n";
                body += "      arx_mem_ctx = memory.buildBrief(projectId, arx_item_id, " +
                        cppStringList(domains) + ", std::vector<std::string>{}, " +
                        std::to_string(std::max(0, budget)) + ", true, false, &arx_brief_info, " +
                        cppString(memoryTaskType) + ", " + cppString(memoryIntent) + ", " +
                        "taskforge::rt::currentRunId(" + cppString(node.id) + "), " +
                        cppString(node.id) + ");\n";
                body += "      memory.recordBriefHits(projectId, taskforge::rt::currentRunId(" +
                        cppString(node.id) + "), " + cppString(node.id) + ", arx_brief_info);\n";
                body += "    }\n";
                body += "    if (!arx_mem_ctx.empty()) std::osyncstream(std::cout) << \"[MEMORIA] contexto injetado em \" << " + cppString(label) + " << \"\\n\";\n";
                std::string runCall = "taskforge::rt::runAgent(" + cppString(node.id) + ", " + cppString(label) + ",\n      " +
                                      rawLiteral(buildAgentSpec(graph, node).dump()) + ", \"\", arx_mem_ctx, " +
                                      (inputContextExpr.empty() ? "std::string()" : inputContextExpr) +
                                      ", taskforge::memory::briefInfoToJson(arx_brief_info).dump());";
                const std::string validationCode = artifactValidationCode(node, mem);
                if (memLearns) {
                    std::string domain = "geral";
                    if (domains.is_array()) {
                        for (const auto& d : domains) if (d.is_string()) { domain = d.get<std::string>(); break; }
                    }
                    std::string failPrefix = "Falha no agente " + label + ": ";
                    body += "    const bool arx_learning_allowed = std::getenv(\"ARESTRIX_AB_ARM\") == nullptr && "
                            "std::getenv(\"ARESTRIX_MEMORY_READONLY\") == nullptr;\n";
                    body += "    try {\n      " + runCall + "\n" + validationCode + "    } catch (const taskforge::rt::AgentFailure& arx_agent_err) {\n";
                    body += "      if (arx_learning_allowed && !taskforge::rt::isInfrastructureErrorClass(arx_agent_err.errorClass())) {\n";
                    body += "        memory.proposeLesson(projectId, " + cppString(domain) +
                            ", \"agent_failure\",\n            std::string(" + cppString(failPrefix) +
                            ") + arx_agent_err.what(), " + cppString(node.id) +
                            ", arx_agent_err.errorClass());\n";
                    body += "      }\n";
                    body += "      throw;\n";
                    body += "    } catch (const std::exception& arx_mem_err) {\n";
                    body += "      if (arx_learning_allowed) memory.proposeLesson(projectId, " + cppString(domain) +
                            ", \"agent_failure\",\n          std::string(" + cppString(failPrefix) +
                            ") + arx_mem_err.what(), " + cppString(node.id) + ", \"agent_exception\");\n";
                    body += "      throw;\n    }\n";
                } else {
                    body += "    " + runCall + "\n" + validationCode;
                }
            } else {
                body = "taskforge::rt::runAgent(" + cppString(node.id) + ", " + cppString(label) + ",\n      " +
                       rawLiteral(buildAgentSpec(graph, node).dump()) +
                       (inputContextExpr.empty() ? ");" : ", \"\", \"\", " + inputContextExpr + ");");
            }
        } else if (node.type == core::TaskflowNodeType::Interaction) {
            const json settings = buildInteractionSpec(graph, node);
            body = "taskforge::rt::runInteraction(" + cppString(node.id) + ", " + cppString(label) + ",\n      " +
                   rawLiteral(settings.dump()) +
                   (inputContextExpr.empty() ? ");" : ", " + inputContextExpr + ");");
        } else if (node.type == core::TaskflowNodeType::Call) {
            const json& cs = node.callSettings;
            const std::string fixedInput = cs.is_object() ? cs.value("input", std::string()) : std::string();
            const std::string pipelineInputs = cs.is_object() && cs.contains("pipelineInputs") &&
                cs["pipelineInputs"].is_object() ? cs["pipelineInputs"].dump() : std::string("{}");
            json source = json::object();
            const bool hasSource = cs.is_object() && cs.contains("source") && cs["source"].is_object();
            source["kind"] = hasSource ? cs["source"].value("kind", std::string("previous")) : std::string("previous");
            source["path"] = hasSource ? cs["source"].value("path", std::string()) : std::string();
            json from = json::array();
            for (const auto* e : edges) {
                if (e->kind == core::EdgeKind::Call) continue;
                if (e->targetNodeId == id) from.push_back(e->sourceNodeId);
            }
            source["from"] = from;
            body = "taskforge::rt::runFlowCall(" + cppString(node.id) + ", " + cppString(label) + ",\n    " +
                   rawLiteral(source.dump()) + ", " + cppString(fixedInput) + ", " +
                   cppString(pipelineInputs) + ");";
        } else if (node.type == core::TaskflowNodeType::Output) {
            std::string src = "";
            std::string dst = "";
            std::string atype = "auto";
            if (node.outputSettings.is_object()) {
                src = node.outputSettings.value("sourcePath", "");
                dst = node.outputSettings.value("destinationPath", "");
                atype = node.outputSettings.value("artifactType", "auto");
            }
            // A entrega vem das configuracoes do vertice (origem/destino), nao do corpo: um vertice
            // criado na interface traz o corpo padrao preenchido e ainda assim precisa copiar o artefato.
            body = "try {\n"
                   "    std::string arx_out_src = " + cppString(src) + ";\n"
                   "    std::string arx_out_dst = " + cppString(dst) + ";\n"
                   "    if (!arx_out_dst.empty() && !arx_out_src.empty() && std::filesystem::exists(arx_out_src)) {\n"
                   "        auto arx_out_parent = std::filesystem::path(arx_out_dst).parent_path();\n"
                   "        if (!arx_out_parent.empty()) std::filesystem::create_directories(arx_out_parent);\n"
                   "        std::filesystem::copy_file(arx_out_src, arx_out_dst, std::filesystem::copy_options::overwrite_existing);\n"
                   "    }\n"
                   "} catch (const std::exception& e) {\n"
                   "    std::cerr << \"[OUTPUT Erro] \" << e.what() << \"\\n\";\n"
                   "}\n";
            if (!node.customLambdaBody.empty()) {
                body += node.customLambdaBody + "\n";
            }
            if (body.find("[OUTPUT_DELIVERY]") == std::string::npos) {
                body += "std::cout << \"[OUTPUT_DELIVERY] {\\\"nodeId\\\": \\\"" + node.id + "\\\", \\\"label\\\": \\\"" + label + "\\\", \\\"source\\\": \\\"" + src + "\\\", \\\"destination\\\": \\\"" + dst + "\\\", \\\"type\\\": \\\"" + atype + "\\\"}\\n\";";
            }
        } else {
            body = node.customLambdaBody.empty()
                ? "std::cout << \"Executando \" << " + cppString(label) + " << \"\\n\";"
                : node.customLambdaBody;
        }

        code += "  auto " + var + " = taskflow.emplace(" + lambdaHead + " {\n";
        code += scope;
        code += indent(body, 4) + "\n";
        code += "  }).name(" + cppString(label) + ");\n";
        if (node.type == core::TaskflowNodeType::Critical) {
            const std::string key = node.criticalSectionId.empty() ? "default" : node.criticalSectionId;
            auto section = criticalVars.find(key);
            if (section != criticalVars.end()) {
                code += "  " + var + ".acquire(" + section->second + ");\n  " +
                        var + ".release(" + section->second + ");\n";
            }
        }
        code += "\n";
    }

    // --- Dependencias ----------------------------------------------------------------------
    code += "  // Dependencias e Precedencias\n";
    std::map<std::string, int> strongIncoming;
    for (const auto* e : edges) {
        if (e->kind == core::EdgeKind::Call) continue;   // chamada nao e precedencia
        if (!loopEdges.count(e->id)) strongIncoming[e->targetNodeId]++;
    }
    std::vector<std::string> entries;
    for (const auto& id : ids) {
        if (!callTargets.count(id) && strongIncoming[id] == 0) entries.push_back(names.at(id));
    }
    if (!entries.empty()) {
        std::string targets;
        for (size_t i = 0; i < entries.size(); ++i) targets += (i ? ", " : "") + entries[i];
        code += "  task_bootstrap.precede(" + targets + ");\n";
    }
    code += "\n";

    int noopCounter = 0;
    for (const auto& id : ids) {
        if (callTargets.count(id)) continue;   // chamavel puro nao tem task de fluxo
        const auto& node = nodes.at(id);
        const std::string& var = names.at(id);

        std::vector<const core::EdgeData*> outEdges;
        for (const auto* e : edges) {
            if (e->sourceNodeId != id || e->kind == core::EdgeKind::Call) continue;
            outEdges.push_back(e);
        }
        if (outEdges.empty()) continue;

        if (isBranching(node)) {
            // O indice retornado pela condicao e a posicao do sucessor em precede():
            // monta o vetor por indice de ramo, preenchendo lacunas com tarefas vazias.
            std::map<int, std::vector<std::string>> byBranch;
            int nextAuto = 0;
            int maxIdx = -1;
            for (const auto* e : outEdges) {
                int idx = -1;
                for (const auto& port : node.outputs) if (port.id == e->sourcePortId) idx = port.conditionBranchIndex;
                if (idx < 0) idx = nextAuto;
                nextAuto = std::max(nextAuto, idx + 1);
                byBranch[idx].push_back(names.at(e->targetNodeId));
                maxIdx = std::max(maxIdx, idx);
            }
            std::vector<std::string> slots;
            for (int i = 0; i <= maxIdx; ++i) {
                auto it = byBranch.find(i);
                if (it == byBranch.end()) {
                    std::string noop = "branch_noop_" + std::to_string(noopCounter++);
                    code += "  auto " + noop + " = taskflow.emplace([]() {}).name(\"_ramo_vazio\");\n";
                    slots.push_back(noop);
                } else if (it->second.size() == 1) {
                    slots.push_back(it->second[0]);
                } else {
                    std::string fan = "branch_fan_" + std::to_string(noopCounter++);
                    code += "  auto " + fan + " = taskflow.emplace([]() {}).name(\"_ramo_multiplo\");\n";
                    for (const auto& t : it->second) code += "  " + fan + ".precede(" + t + ");\n";
                    slots.push_back(fan);
                }
            }
            std::string targets;
            for (size_t i = 0; i < slots.size(); ++i) targets += (i ? ", " : "") + slots[i];
            code += "  " + var + ".precede(" + targets + ");\n";
        } else {
            for (const auto* e : outEdges) {
                if (loopEdges.count(e->id)) {
                    code += "  // Aresta de retorno ignorada (" + commentSafe(id) + " -> " + commentSafe(e->targetNodeId) +
                            "): lacos em Taskflow exigem um no de condicao.\n";
                    continue;
                }
                code += "  " + var + ".precede(" + names.at(e->targetNodeId) + ");\n";
            }
        }
    }

    code += "\n  std::osyncstream(std::cout) << \">>> Disparando execucao no pool de threads...\\n\";\n";
    code += "  auto start = std::chrono::high_resolution_clock::now();\n\n";
    code += "  executor.run(taskflow).get();\n";
    if (inputContextExpr.empty()) {
        code += "  taskforge::rt::drainAsyncCalls();\n";
        code += "  taskforge::rt::finishTrace(true);\n";
    }
    code += "\n";
    code += "  auto end = std::chrono::high_resolution_clock::now();\n";
    code += "  auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();\n";
    if (inputContextExpr.empty()) code += "  arx_mem_index();\n";
    code += "  arx_mem_flush();\n";
    code += "  std::cout << \">>> Pipeline concluido com sucesso em \" << elapsed_ms << \" ms.\\n\";\n";
    code += "  } catch (const std::exception& ex) {\n";
    code += "    arx_mem_flush();\n";
    if (inputContextExpr.empty()) {
        code += "    taskforge::rt::drainAsyncCalls();\n";
        code += "    taskforge::rt::finishTrace(false);\n";
        code += "    arx_mem_index();\n";
    }
    code += "    std::cerr << \">>> [ERRO] Pipeline interrompido: \" << ex.what() << std::endl;\n";
    code += "    return 1;\n";
    code += "  }\n";
    code += "  return 0;\n";
    code += "}\n";

    return code;
}

// ---------------------------------------------------------------------------
// Subflows chamaveis: cada alvo vira uma funcao nativa no mesmo executavel.
// ---------------------------------------------------------------------------
std::map<std::string, std::string> TaskflowGenerator::generateSubflowSources(const core::Graph& graph,
                                                                             const std::string& subflowPrefix,
                                                                             size_t depth) {
    if (depth > 8) {
        throw std::runtime_error("Subflows aninhados excedem a profundidade maxima (8).");
    }
    std::set<std::string> targets;
    for (const auto* edge : sortedEdges(graph)) {
        if (edge->kind != core::EdgeKind::Call) continue;
        const auto it = graph.getNodes().find(edge->targetNodeId);
        if (it != graph.getNodes().end() && isSubflowTarget(it->second)) targets.insert(edge->targetNodeId);
    }

    std::string code;
    size_t index = 0;
    for (const auto& targetId : targets) {
        const auto& node = graph.getNodes().at(targetId);
        if (!node.childGraph.is_object() || !node.childGraph.contains("nodes") ||
            !node.childGraph["nodes"].is_array() || node.childGraph["nodes"].empty()) {
            throw std::runtime_error("Subflow chamavel sem childGraph: " + targetId);
        }
        core::Graph child;
        try {
            child.fromJson(node.childGraph);
        } catch (const std::exception& ex) {
            throw std::runtime_error("Subflow '" + targetId + "' com childGraph invalido: " + ex.what());
        }
        if (child.getNodes().empty()) {
            throw std::runtime_error("Subflow chamavel vazio: " + targetId);
        }

        const std::string fn = subflowFunctionName(index, targetId, subflowPrefix);
        const std::string ns = fn;
        const std::string childPrefix = subflowPrefix + "n" + std::to_string(index) + "_" +
            sanitizeIdentifier(targetId) + "_";
        std::string childSource = generateSource(child, "arx_subflow_input", childPrefix);
        const std::string anchor = "struct AgentContext {";
        const size_t anchorPos = childSource.find(anchor);
        if (anchorPos == std::string::npos) {
            throw std::runtime_error("Falha ao gerar subflow '" + targetId + "': ancora AgentContext ausente.");
        }
        childSource.insert(anchorPos, "namespace " + ns + " {\n\n");
        const std::string mainSig = "int main(int argc, char* argv[]) {";
        const size_t mainPos = childSource.find(mainSig);
        if (mainPos == std::string::npos) {
            throw std::runtime_error("Falha ao gerar subflow '" + targetId + "': main ausente.");
        }
        childSource.replace(mainPos, mainSig.size(),
                            "int arx_main(int argc, char* argv[], const std::string& arx_subflow_input) {");
        childSource += "\n} // namespace " + ns + "\n\n";

        struct SubflowOutput {
            std::string name;
            std::string first;
            std::string second;
        };
        std::vector<SubflowOutput> outputPaths;
        bool hasOutputNode = false;
        for (const auto& pair : child.getNodes()) {
            const auto& childNode = pair.second;
            if (childNode.type != core::TaskflowNodeType::Output) continue;
            hasOutputNode = true;
            std::string src;
            std::string dst;
            if (childNode.outputSettings.is_object()) {
                src = childNode.outputSettings.value("sourcePath", std::string());
                dst = childNode.outputSettings.value("destinationPath", std::string());
            }
            if (!src.empty() || !dst.empty()) {
                outputPaths.push_back({
                    childNode.label.empty() ? childNode.id : childNode.label, src, dst
                });
            }
        }
        if (!hasOutputNode) {
            for (const auto& pair : child.getNodes()) {
                const auto& childNode = pair.second;
                if (childNode.type == core::TaskflowNodeType::Agent ||
                    childNode.type == core::TaskflowNodeType::Interaction ||
                    childNode.type == core::TaskflowNodeType::Mcp) {
                    outputPaths.push_back({
                        childNode.label.empty() ? childNode.id : childNode.label,
                        ".arestrix/out/" + childNode.id + ".txt",
                        std::string()
                    });
                }
            }
        }

        const bool structuredPipeline = node.pipelineInterface.is_object() &&
            node.pipelineInterface.contains("outputs") &&
            node.pipelineInterface["outputs"].is_array();

        std::ostringstream wrapper;
        wrapper << "extern \"C\" const char* " << fn << "_run(const char* input) {\n";
        wrapper << "  const std::string arx_input = input ? std::string(input) : std::string();\n";
        wrapper << "  if (" << ns << "::arx_main(0, nullptr, arx_input) != 0) return nullptr;\n";
        wrapper << "  static thread_local std::string arx_result;\n";
        wrapper << "  arx_result.clear();\n";
        wrapper << "  auto arx_read_output = [&](const std::string& first, const std::string& second) -> std::string {\n";
        wrapper << "    if (first.empty() && second.empty()) return std::string();\n";
        wrapper << "    std::ifstream in(first.empty() ? second : first, std::ios::binary);\n";
        wrapper << "    if (!in && !second.empty()) in.open(second, std::ios::binary);\n";
        wrapper << "    if (!in) return std::string();\n";
        wrapper << "    std::ostringstream data; data << in.rdbuf(); return data.str();\n";
        wrapper << "  };\n";
        if (structuredPipeline) {
            wrapper << "  taskforge::Json arx_pipeline = taskforge::Json::object();\n";
            wrapper << "  arx_pipeline[\"kind\"] = \"pipeline\";\n";
            wrapper << "  taskforge::Json arx_outputs = taskforge::Json::array();\n";
        }
        for (const auto& output : outputPaths) {
            wrapper << "  {\n";
            wrapper << "    std::string arx_content = arx_read_output(" << cppString(output.first) << ", "
                    << cppString(output.second) << ");\n";
            wrapper << "    if (arx_result.size() < 16000 && !arx_content.empty()) {\n";
            wrapper << "      std::string arx_chunk = arx_content;\n";
            wrapper << "      if (arx_chunk.size() > 16000 - arx_result.size()) arx_chunk.resize(16000 - arx_result.size());\n";
            wrapper << "      arx_result += arx_chunk;\n";
            wrapper << "    }\n";
            if (structuredPipeline) {
                const std::string path = !output.first.empty() ? output.first : output.second;
                wrapper << "    arx_outputs.push_back(taskforge::Json{{\"name\", " << cppString(output.name)
                        << "}, {\"path\", " << cppString(path) << "}, {\"content\", arx_content}});\n";
            }
            wrapper << "  }\n";
        }
        if (structuredPipeline) {
            wrapper << "  arx_pipeline[\"output\"] = arx_result;\n";
            wrapper << "  arx_pipeline[\"outputs\"] = arx_outputs;\n";
            wrapper << "  static thread_local std::string arx_structured;\n";
            wrapper << "  arx_structured = arx_pipeline.dump();\n";
            wrapper << "  return arx_structured.c_str();\n";
        } else {
            wrapper << "  return arx_result.c_str();\n";
        }
        wrapper << "}\n\n";

        code += "// Subflow " + targetId + "\n";
        code += childSource;
        code += wrapper.str();
        auto nested = generateSubflowSources(child, childPrefix, depth + 1);
        for (const auto& [nestedName, nestedSource] : nested) {
            (void)nestedName;
            code += nestedSource;
        }
        ++index;
    }

    std::map<std::string, std::string> sources;
    if (!code.empty()) sources["subflows.cpp"] = code;
    return sources;
}


// ---------------------------------------------------------------------------
// Exportacao (CMake / Makefile / scripts MSVC)
// ---------------------------------------------------------------------------
std::string TaskflowGenerator::generateCMakeLists(const core::Graph& graph) {
    const auto& meta = graph.getMetadata();
    std::string binName = meta.compilerConfig.outputBinaryName.empty() ? "pipeline_app" : meta.compilerConfig.outputBinaryName;
    std::string proj = sanitizeIdentifier(meta.graphName.empty() ? "pipeline" : meta.graphName);
    const std::string sources = graphHasCallableSubflow(graph) ? "main.cpp subflows.cpp" : "main.cpp";

    return "cmake_minimum_required(VERSION 3.20)\n"
           "project(" + proj + " CXX)\n\n"
           "set(CMAKE_CXX_STANDARD 20)\n"
           "set(CMAKE_CXX_STANDARD_REQUIRED ON)\n"
           "set(CMAKE_CXX_EXTENSIONS OFF)\n\n"
           "# Raiz de uma instalacao do Arestrix (contem third_party/, CppCore/src e runtime/lib).\n"
           "set(ARESTRIX_HOME \"$ENV{ARESTRIX_HOME}\" CACHE PATH \"Raiz do Arestrix\")\n"
           "if(NOT ARESTRIX_HOME)\n"
           "  message(FATAL_ERROR \"Defina ARESTRIX_HOME (cmake -DARESTRIX_HOME=...)\")\n"
           "endif()\n\n"
           "if(MSVC)\n"
           "  add_compile_options(/EHsc /W4 /O2 /permissive- /utf-8)\n"
           "else()\n"
           "  add_compile_options(-Wall -Wextra -O3 -pthread)\n"
           "endif()\n\n"
           "find_library(ARESTRIX_CORE arestrix_core PATHS \"${ARESTRIX_HOME}/runtime/lib\" NO_DEFAULT_PATH REQUIRED)\n"
           "add_executable(" + binName + " " + sources + ")\n"
           "target_include_directories(" + binName + " PRIVATE\n"
           "  \"${ARESTRIX_HOME}/third_party/taskflow\"\n"
           "  \"${ARESTRIX_HOME}/CppCore/src\"\n"
           "  \"${ARESTRIX_HOME}/third_party/simdjson/singleheader\")\n"
           "find_package(Threads REQUIRED)\n"
           "target_link_libraries(" + binName + " PRIVATE ${ARESTRIX_CORE} Threads::Threads)\n"
           "if(WIN32)\n"
           "  target_link_libraries(" + binName + " PRIVATE winhttp advapi32 ole32 shell32 user32)\n"
           "endif()\n";
}

std::string TaskflowGenerator::generateMakefile(const core::Graph& graph) {
    const auto& meta = graph.getMetadata();
    std::string binName = meta.compilerConfig.outputBinaryName.empty() ? "pipeline_app" : meta.compilerConfig.outputBinaryName;
    const std::string sources = graphHasCallableSubflow(graph) ? "main.cpp subflows.cpp" : "main.cpp";

    return "# Makefile para " + commentSafe(meta.graphName) + " (C++20)\n"
           "# Use: make ARESTRIX_HOME=/caminho/do/arestrix\n"
           "ARESTRIX_HOME ?= $(shell echo $$ARESTRIX_HOME)\n"
           "CXX = g++\n"
           "CXXFLAGS = -std=c++20 -O3 -Wall -pthread \\\n"
           "  -I$(ARESTRIX_HOME)/third_party/taskflow -I$(ARESTRIX_HOME)/CppCore/src \\\n"
           "  -I$(ARESTRIX_HOME)/third_party/simdjson/singleheader\n"
           "TARGET = " + binName + "\n\n"
           "all: $(TARGET)\n\n"
           "$(TARGET): " + sources + "\n"
           "\t$(CXX) $(CXXFLAGS) " + sources + " $(ARESTRIX_HOME)/runtime/lib/libarestrix_core.a -o $(TARGET)\n\n"
           "clean:\n"
           "\trm -f $(TARGET) $(TARGET).exe\n";
}

TaskflowGenerator::MsvcScripts TaskflowGenerator::generateMsvcBuildScript(const core::Graph& graph) {
    const auto& meta = graph.getMetadata();
    std::string binName = meta.compilerConfig.outputBinaryName.empty() ? "pipeline_app" : meta.compilerConfig.outputBinaryName;

    const std::string flags =
        "/nologo /std:c++20 /EHsc /O2 /MD /utf-8 /permissive- /Zc:__cplusplus "
        "/I\"%ARESTRIX_HOME%\\third_party\\taskflow\" /I\"%ARESTRIX_HOME%\\CppCore\\src\" "
        "/I\"%ARESTRIX_HOME%\\third_party\\simdjson\\singleheader\" "
        + std::string(graphHasCallableSubflow(graph) ? "main.cpp subflows.cpp /Fe:\"" : "main.cpp /Fe:\"") +
        binName + ".exe\" "
        "/link \"%ARESTRIX_HOME%\\runtime\\lib\\arestrix_core.lib\" winhttp.lib ws2_32.lib advapi32.lib ole32.lib shell32.lib user32.lib";

    MsvcScripts scripts;
    scripts.bat = "@echo off\r\n"
                  "if \"%ARESTRIX_HOME%\"==\"\" (echo Defina ARESTRIX_HOME & exit /b 1)\r\n"
                  "echo >>> Compilando " + commentSafe(meta.graphName) + " com MSVC (C++20)...\r\n"
                  "cl.exe " + flags + "\r\n"
                  "if %errorlevel% equ 0 (echo >>> Compilacao concluida) else (echo >>> Erro na compilacao & exit /b 1)\r\n";
    scripts.ps1 = "# Execute em um 'Developer PowerShell for VS' (cl.exe no PATH).\n"
                  "if (-not $env:ARESTRIX_HOME) { Write-Error 'Defina ARESTRIX_HOME'; exit 1 }\n"
                  "Write-Host '>>> Compilando " + commentSafe(meta.graphName) + " com MSVC (C++20)...' -ForegroundColor Cyan\n"
                  "cmd /c \"build.bat\"\n"
                  "exit $LASTEXITCODE\n";
    return scripts;
}

} // namespace compiler
} // namespace taskforge
