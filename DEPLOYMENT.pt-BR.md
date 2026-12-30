# Guia de Implantação Corporativa

[English](DEPLOYMENT.md) · [Central de Documentação](docs/README.md) · [Gate de Release](docs/pt-BR/release.md)

> **Público-alvo:** TI Corporativa, Administradores de Rede, DevSecOps e Engenharia de Endpoints (Intune / SCCM / Active Directory GPO / AppLocker / WDAC).
>
> **Zero barreira para usuários open source:** Todos os mecanismos corporativos de assinatura e empacotamento abaixo são **estritamente opcionais (opt-in)**. Desenvolvedores e usuários individuais podem clonar, compilar (`python CppCore/dev.py`) e usar o Arestrix ou compilar pipelines sem certificados, sem WiX Toolset e sem privilégios administrativos.

---

## 1. Modelo de Responsabilidade

O Arestrix é um software de código aberto em C++20 sob licença MIT. Empresas normalmente utilizam o Arestrix em dois cenários:

1. **Compilação interna do próprio Arestrix** (`arestrix.exe`, `arestrix-cli.exe`, `arestrix-gateway.exe`, `arestrix-memory.exe`, `arestrix-mcp-biblioteca.exe`) para estações de engenharia e servidores de CI/CD.
2. **Geração de executáveis independentes de pipelines (Runners)** (`pipeline_app.exe` exportado como `<runner>.exe`) para distribuição interna nas estações de usuários finais.

Como qualquer recompilação ou customização invalida assinaturas digitais externas, **a assinatura Authenticode e a distribuição interna são de responsabilidade da PKI e da equipe de TI da organização**. O repositório entrega ganchos nativos no CMake, metadados de versão e manifesto embutidos, flags de build reproduzível, empacotamento CPack WiX (`.msi`) e scripts prontos para Intune/SCCM, permitindo integrar a CA interna sem alterar o código-fonte do Arestrix.

---

## 2. Metadados Windows, Manifesto de Execução e Build Reprodutível

Para reduzir falsos positivos do Windows Defender, soluções corporativas de EDR e heurísticas de elevação UAC do Windows, o Arestrix embute automaticamente metadados padrão PE nos builds Windows (tanto nos binários do Arestrix quanto nos executáveis gerados a partir de grafos):

### 2.1 Metadados de Versão (`VERSIONINFO` / `.rc`)

- **Executáveis do Arestrix (`CMakeLists.txt` + `CppCore/resources/version.rc.in`):** Todos os executáveis Windows (`arestrix.exe`, `arestrix-cli.exe`, `arestrix-gateway.exe`, `arestrix-memory.exe`, `arestrix-mcp-biblioteca.exe`) embutem `FileDescription`, `ProductName`, `CompanyName`, `FileVersion`, `ProductVersion`, `InternalName`, `OriginalFilename` e `LegalCopyright` gerados dinamicamente a partir de `version.txt`.
  - Empresas que compilam internamente podem personalizar opcionalmente os metadados do fabricante para inventário e políticas de EDR:
    ```powershell
    cmake -S . -B build -G Ninja `
      -DARESTRIX_COMPANY_NAME="Contoso TI" `
      -DARESTRIX_PRODUCT_NAME="Arestrix (Interno)" `
      -DARESTRIX_LEGAL_COPYRIGHT="Build Interno - Contoso"
    ```
- **Executáveis de pipelines gerados (`BuildService.cpp`):** Ao compilar um grafo com MSVC, o Arestrix gera e vincula automaticamente `pipeline_app.rc` (`VS_VERSION_INFO`) preenchido a partir de `arestrix.project.json` (`runner.title`/`name`, `runner.version`/`version`, `runner.packaging.publisher`, `runner.outputName`) com fallbacks seguros. Isso também garante que o `intune_detection_rule.ps1` consiga ler `VersionInfo.ProductVersion` no executável instalado.

### 2.2 Manifesto de Execução (`app.manifest` — Princípio do Menor Privilégio)

- Tanto os **executáveis do Arestrix (`CppCore/resources/app.manifest`)** quanto os **executáveis gerados (`BuildService.cpp`)** embutem um manifesto XML explícito declarando:
  - `<requestedExecutionLevel level="asInvoker" uiAccess="false"/>` — impede que a heurística de detecção de instaladores do Windows acione prompts desnecessários de UAC em máquinas de usuários sem privilégios administrativos (mesmo se um runner tiver nomes como `update_relatorios.exe` ou `setup_auditoria.exe`).
  - GUID de compatibilidade Windows 10/11 (`{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}`).
  - `<longPathAware>true</longPathAware>`.

### 2.3 Build Reprodutível

Habilitado por padrão (`-DARESTRIX_REPRODUCIBLE_BUILD=ON`) para remover caminhos locais absolutos e carimbos de data/hora variáveis dos binários, facilitando a auditoria de hashes SHA-256 pelos times de segurança:

| Compilador | Flags Ativas | Como Desativar (Opt-out) |
| :--- | :--- | :--- |
| **MSVC (CMake do Arestrix)** | `/Brepro` (compilador e linker), `/PDBALTPATH:%_PDB%` e, no VS 2022+ (`MSVC_VERSION >= 1930`), `/experimental:deterministic` + `/pathmap:<src>=.` + `/pathmap:<build>=build` | `-DARESTRIX_REPRODUCIBLE_BUILD=OFF` (ou `dev.py --no-reproducible`) |
| **GCC / Clang (CMake do Arestrix)** | `-ffile-prefix-map=<src>=.` e `-ffile-prefix-map=<build>=build` | `-DARESTRIX_REPRODUCIBLE_BUILD=OFF` |
| **Runners Gerados (`BuildService`)** | MSVC: `/Brepro` + `/PDBALTPATH:%_PDB%`; GCC/Clang: `-ffile-prefix-map` | Variável de ambiente `ARESTRIX_REPRODUCIBLE_BUILD=0` |

---

## 3. Assinatura Digital Authenticode

### 3.1 Ganchos de Assinatura no CMake (Opt-In)

A assinatura vem **desligada por padrão** (`-DARESTRIX_SIGN_BINARIES=OFF`). Quando ativada, o CMake invoca [`cmake/sign_binary.cmake`](cmake/sign_binary.cmake) como etapa `POST_BUILD` em cada executável Windows **antes** de copiá-lo para a raiz do repositório.

> **Regra de segurança:** A senha de arquivos `.pfx` é lida **exclusivamente** da variável de ambiente `ARESTRIX_SIGN_PFX_PASSWORD` em tempo de execução do build e nunca é gravada no `CMakeCache.txt` ou no `build.ninja`.

#### Opção A: Certificado no Repositório do Windows (Recomendado para CI/HSM/AD CS)

```powershell
$env:ARESTRIX_SIGN_THUMBPRINT    = "0123456789ABCDEF0123456789ABCDEF01234567"
$env:ARESTRIX_SIGN_TIMESTAMP_URL = "http://timestamp.digicert.com" # ou servidor TSA RFC 3161 interno

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DARESTRIX_SIGN_BINARIES=ON `
  -DARESTRIX_SIGN_CERT_STORE=My `
  -DARESTRIX_SIGN_MACHINE_STORE=OFF
cmake --build build
```

O mesmo gancho pode ser acionado pelo `dev.py`:

```powershell
$env:ARESTRIX_SIGN_THUMBPRINT = "0123456789ABCDEF0123456789ABCDEF01234567"
python CppCore/dev.py --no-run --sign
```

#### Opção B: Arquivo `.pfx` + Senha por Variável de Ambiente

```powershell
$env:ARESTRIX_SIGN_PFX           = "C:\segredos\corp-codesign.pfx"
$env:ARESTRIX_SIGN_PFX_PASSWORD  = "<segredo-do-cofre>"
$env:ARESTRIX_SIGN_TIMESTAMP_URL = "http://tsa.interno.empresa/rfc3161"

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DARESTRIX_SIGN_BINARIES=ON
cmake --build build
```

#### Opção C: Redes Isoladas (Air-Gapped / Sem Acesso Externo)

Defina `ARESTRIX_SIGN_TIMESTAMP_URL` como `NONE` (ou string vazia) para omitir `/tr` e, se a máquina de build ainda não confiar na CA raiz interna, desative a verificação pós-assinatura com `-DARESTRIX_SIGN_VERIFY=OFF`:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DARESTRIX_SIGN_BINARIES=ON `
  -DARESTRIX_SIGN_THUMBPRINT="0123456789ABCDEF..." `
  -DARESTRIX_SIGN_TIMESTAMP_URL=NONE `
  -DARESTRIX_SIGN_VERIFY=OFF
cmake --build build
```

#### Resumo das Variáveis de Assinatura (CMake e Scripts PowerShell)

| Variável | Padrão | Finalidade |
| :--- | :--- | :--- |
| `ARESTRIX_SIGN_BINARIES` (CMake) | `OFF` | Ativa a assinatura Authenticode no `POST_BUILD` dos executáveis do Arestrix. |
| `ARESTRIX_SIGN_THUMBPRINT` | *(vazio)* | Thumbprint SHA-1 do certificado no repositório Windows (`/sha1`). |
| `ARESTRIX_SIGN_PFX` | *(vazio)* | Caminho de um arquivo `.pfx` (`/f`). Usado quando o thumbprint não é informado. |
| `ARESTRIX_SIGN_PFX_PASSWORD` (somente env) | *(vazio)* | Senha do `.pfx` (`/p`). Nunca persistida no cache do CMake. |
| `ARESTRIX_SIGN_TIMESTAMP_URL` | `http://timestamp.digicert.com` | URL do servidor TSA RFC 3161 (`/tr`). Use `NONE` ou `""` em redes isoladas. |
| `ARESTRIX_SIGN_CERT_STORE` | `My` | Nome do repositório de certificados (`/s`). |
| `ARESTRIX_SIGN_MACHINE_STORE` | `OFF` | Adiciona `/sm` para usar `LocalMachine\<store>` em vez de `CurrentUser`. |
| `ARESTRIX_SIGN_VERIFY` | `ON` | Executa `signtool verify /pa /v` após assinar. |
| `ARESTRIX_SIGNTOOL_EXECUTABLE` (CMake) | *(auto-detectado)* | Caminho explícito para o `signtool.exe` (busca automática no `PATH` e Windows Kits 10). |

### 3.2 Assinatura em Lote dos Binários e Runners Gerados

Use [`scripts/sign-windows.ps1`](scripts/sign-windows.ps1) para assinar em lote os binários do Arestrix, instaladores `.msi`, binários opcionais do runtime local ou pastas de runners independentes exportados:

```powershell
# 1. Assinar em lote todos os executáveis compilados do Arestrix
$env:ARESTRIX_SIGN_THUMBPRINT    = "0123456789ABCDEF0123456789ABCDEF01234567"
$env:ARESTRIX_SIGN_TIMESTAMP_URL = "http://tsa.interno.empresa/rfc3161"
pwsh scripts/sign-windows.ps1

# 2. Assinar em lote uma pasta de runner independente exportado (.exe + .msi + .msix)
$runnerArtifacts = Get-ChildItem -Path ".\meu-projeto\dist\runner" -Include "*.exe","*.msi","*.msix" -Recurse |
    Select-Object -ExpandProperty FullName
pwsh scripts/sign-windows.ps1 -Path $runnerArtifacts

# 3. Assinar também arquivos opcionais do runtime local llama.cpp
pwsh scripts/sign-windows.ps1 -RuntimePath "$env:LOCALAPPDATA\Arestrix\runtime"
```

### 3.3 Integridade Criptográfica Complementar (Manifesto Ed25519 do Runner)

Além da assinatura Authenticode do executável PE, o Arestrix oferece assinatura Ed25519 do manifesto de runners exportados (`runner_manifest.json` + `runner_manifest.json.sig`):

- Na exportação: defina `ARESTRIX_RUNNER_SIGNING_KEY` (ou `ARESTRIX_RUNNER_SIGNING_KEY_FILE`) com uma seed Ed25519 de 32 bytes em hexadecimal.
- Na compilação do Studio: opcionalmente fixe a chave pública confiável via `-DARESTRIX_RUNNER_TRUST_ANCHOR=<chave-publica-64-hex>`.
- Verificação via CLI: `arestrix-cli verify-runner <runner_manifest.json> --public-key <hex> --required`.

---

## 4. Empacotamento Corporativo e Implantação Silenciosa (MSI / MSIX / Intune / SCCM / GPO)

### 4.1 Gerando um Instalador `.msi` do Arestrix com CPack + WiX

Pré-requisitos: compilar o frontend (`npm ci && npm run build`), compilar os alvos nativos via CMake e possuir o **WiX Toolset** instalado na máquina de empacotamento.

```powershell
# 1. Compilar frontend e alvos nativos C++20 (opcionalmente já assinando os binários)
npm ci
npm run build
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DARESTRIX_SIGN_BINARIES=ON `
  -DARESTRIX_COMPANY_NAME="Contoso TI" `
  -DARESTRIX_CPACK_WIX_INSTALL_SCOPE=perMachine
cmake --build build

# 2. Gerar o instalador MSI via CPack
cpack --config build/CPackConfig.cmake -G WIX -B release

# 3. Assinar o MSI gerado com o mesmo certificado corporativo
$msi = Get-ChildItem release\Arestrix-*.msi | Sort-Object LastWriteTime -Descending | Select-Object -First 1
pwsh scripts/sign-windows.ps1 -Path $msi.FullName
```

> **Observação:** Use `-DARESTRIX_CPACK_WIX_INSTALL_SCOPE=perUser` para instalação por usuário sem elevação, ou ajuste `-DARESTRIX_CPACK_WIX_UPGRADE_GUID=<GUID>` caso mantenha um fork corporativo separado.

#### Implantação Silenciosa do MSI do Arestrix (Intune / SCCM / Active Directory GPO)

```cmd
:: Instalação silenciosa por máquina com log detalhado
msiexec.exe /i "Arestrix-2.10.0-win64.msi" /qn /norestart ALLUSERS=1 /l*v "%TEMP%\arestrix_install.log"

:: Desinstalação silenciosa
msiexec.exe /x "Arestrix-2.10.0-win64.msi" /qn /norestart /l*v "%TEMP%\arestrix_uninstall.log"
```

### 4.2 Empacotamento de Runners Independentes Exportados (MSI / MSIX + Intune)

Ao exportar um projeto com `runner.packaging.format` definido como `"msi-installer"` ou `"msix-package"`, o Arestrix gera o kit completo de empacotamento dentro da pasta de saída do runner (`dist/runner/`):

- **MSI (`msi-installer`):** `installer.wxs`, `build_msi.ps1`, `build_msi.bat`, `intune_detection_rule.ps1`, `intune_install_command.txt`, `SHA256SUMS`.
  - Executar `pwsh build_msi.ps1` compila `<AppId>.msi`. Quando `ARESTRIX_SIGN_THUMBPRINT` ou `ARESTRIX_SIGN_PFX` estiver definido no ambiente, o `build_msi.ps1` assina automaticamente **tanto** o executável `.exe` do runner (antes de empacotar) **quanto** o `.msi` final.
  - Comando padrão de implantação silenciosa:
    ```cmd
    msiexec.exe /i "<AppId>.msi" /qn ALLUSERS=1 /norestart /l*v "%TEMP%\<AppId>_install.log"
    ```
- **MSIX (`msix-package`):** `AppxManifest.xml`, `package_msix.ps1`, `intune_detection_rule.ps1`, `SHA256SUMS`.
  - Executar `pwsh package_msix.ps1` empacota `<AppId>.msix` com `MakeAppx.exe` e o assina automaticamente quando `ARESTRIX_SIGN_THUMBPRINT` ou `ARESTRIX_SIGN_PFX` estiver definido.
- **Regra de Detecção Intune:** Importe o script `intune_detection_rule.ps1` gerado como regra de detecção PowerShell personalizada. Ele valida tanto o `VersionInfo.ProductVersion` embutido no executável quanto as chaves de desinstalação do Registro do Windows.

### 4.3 Política Corporativa Opcional via GPO / MDM

Para fixar todas as estações e runners no `arestrix-gateway` interno (bloqueando chamadas diretas a provedores externos de IA):

```text
ARESTRIX_AI_GATEWAY_URL=https://gateway.interno.empresa
ARESTRIX_AI_GATEWAY_KEY=av_<chave-virtual>
ARESTRIX_REQUIRE_AI_GATEWAY=1
ARESTRIX_AI_GATEWAY_POLICY=locked
```

Combine essas variáveis de ambiente de máquina com regras de firewall de saída permitindo que as estações acessem apenas `gateway.interno.empresa:443`.

---

## 5. Matriz de Rede em Tempo de Execução (Firewall e Proxy)

O Arestrix **não** envia telemetria externa, analytics ou relatórios automáticos de erro. Toda comunicação de rede ocorre apenas em loopback ou para destinos explicitamente configurados.

### 5.1 Portas Locais de Escuta (Entrada)

| Binário / Processo | Endereço e Porta | Protocolo | Exposição | Observações |
| :--- | :--- | :--- | :--- | :--- |
| `arestrix.exe` (Studio) | `127.0.0.1:<efêmera>` | HTTP / WebSocket | Somente loopback | Ponte FastWebUI/CivetWeb embutida para Edge WebView2 (Windows) ou WebKitGTK (Linux). |
| `llama-server.exe` (runtime local gerenciado, opcional) | `127.0.0.1:<efêmera>` | HTTP | Somente loopback | Iniciado apenas quando o usuário ativa o runtime local gerenciado. |
| `arestrix-gateway.exe` (opcional) | `127.0.0.1:8787` (padrão; configurável) | HTTP | Loopback por padrão | Coloque atrás de um reverse proxy TLS (nginx/Caddy/IIS) para exposição em rede corporativa. |
| `arestrix-memory.exe serve` (opcional) | `127.0.0.1:8790` (padrão; `--host`/`--port`) | HTTP (`/mcp` + REST) | Loopback por padrão | Exige Bearer token (`ARESTRIX_INSTITUTION_TOKENS` ou `--tokens-file`). Use reverse proxy TLS na rede. |
| `arestrix-memory.exe mcp` / `arestrix-mcp-biblioteca.exe` | Nenhuma | stdio (JSON-RPC) | IPC local apenas | Não abre sockets de rede. |

### 5.2 Conexões de Saída (Egresso)

| Recurso | Destino | Protocolo / Porta | Quando Fica Ativo |
| :--- | :--- | :--- | :--- |
| **AI Gateway Corporativo** | `ARESTRIX_AI_GATEWAY_URL` configurada | HTTPS / TCP 443 (ou customizada) | Topologia corporativa recomendada; elimina saída direta das estações para provedores externos. |
| **Provedores de IA Diretos** | Endpoints configurados (`api.openai.com`, `api.anthropic.com`, `generativelanguage.googleapis.com`, `api.deepseek.com`, `api.groq.com`, `api.mistral.ai` etc.) | HTTPS / TCP 443 | Apenas quando usado em modo direto (sem `arestrix-gateway`). |
| **LLM Local Externo** | `http://localhost:11434/v1` (ou `LOCAL_LLM_BASE_URL`) | HTTP / TCP 11434 | Apenas quando configurado servidor local OpenAI-compatible externo (ex.: Ollama). |
| **Azure Key Vault (opcional)** | `https://<vault>.vault.azure.net` + IMDS `http://169.254.169.254` | HTTPS 443 / HTTP 80 | Apenas quando `runner.vault.provider` for `azure-key-vault` ou `hybrid`. |
| **Servidores MCP Remotos (opcional)** | URLs configuradas no projeto/workspace | HTTPS 443 (SSE / Streamable HTTP) | Apenas para servidores MCP remotos explicitamente aprovados. |
| **Sincronização Git (opcional)** | Remoto Git configurado (GitHub, GitLab, Azure DevOps, Bitbucket) | HTTPS 443 / SSH 22 | Apenas quando o sync Git do projeto estiver habilitado. |
| **Downloads Sob Demanda (Modelos / Runtime)** | `github.com`, `objects.githubusercontent.com`, `huggingface.co` | HTTPS / TCP 443 | Apenas quando o usuário solicita download do llama.cpp, modelos GGUF ou pesos Kompress. Pode ser bloqueado integralmente em redes isoladas. |
| **Carimbo de Tempo Authenticode (Somente Build/CI)** | `ARESTRIX_SIGN_TIMESTAMP_URL` (padrão `http://timestamp.digicert.com`) | HTTP/HTTPS (RFC 3161) | Somente em máquinas de build com assinatura ativada; use `NONE` em CI isolado. |

---

## 6. Diretórios de Escrita em Disco (AppLocker / WDAC / EDR)

Use a tabela abaixo para criar **regras de Publicador (Publisher)** — abordagem recomendada com o certificado interno da empresa — e exclusões mínimas de caminho:

| Finalidade | Caminho no Windows | Caminho no Linux | Observações |
| :--- | :--- | :--- | :--- |
| **Instalação Arestrix (CPack MSI, por máquina)** | `C:\Program Files\Arestrix\` | `/usr/lib/arestrix/` (`.deb`) | Somente leitura em runtime. Prefira regra de Publicador no AppLocker/WDAC. |
| **Instalação Arestrix (Inno Setup, por usuário)** | `%LOCALAPPDATA%\Programs\Arestrix\` | N/A | Somente leitura em runtime. |
| **Runners Exportados (WiX MSI, por máquina)** | `C:\Program Files\Arestrix\Runners\<AppId>\` | Customizável | Pasta somente leitura; assine `<runner>.exe` para confiança por Publicador. |
| **Configuração do usuário (Studio)** | `%APPDATA%\Arestrix\studio.config.json` | `~/.config/arestrix/studio.config.json` (`$XDG_CONFIG_HOME`) | Preferências JSON apenas; **nunca** armazena chaves de API. |
| **Logs do Studio** | `%LOCALAPPDATA%\Arestrix\logs\studio.log` | `~/.local/state/arestrix/studio.log` (`$XDG_STATE_HOME`) | Rotação automática em 5 MB (`studio.log.1`). |
| **Runtime local, modelos e cache CCR** | `%LOCALAPPDATA%\Arestrix\{runtime,models,ccr}\` | `~/.local/share/arestrix/{runtime,models,ccr}/` (`$XDG_DATA_HOME`) | Sobrescrevível via `ARESTRIX_DATA_DIR`. Nota: `runtime\` contém `llama-server.exe` se modelos locais forem usados. |
| **Compilação de projetos e build do runner** | `<projectRoot>\.arestrix\build\` | `<projectRoot>/.arestrix/build/` | Studio/CLI grava `main.cpp`, `pipeline_app.rc`, `pipeline_app.manifest`, `pipeline_app.exe` aqui durante o desenvolvimento. **Nota AppLocker/WDAC:** Estações de desenvolvimento que compilam pipelines precisam de permissão para compilação nesse diretório; estações de usuários finais executando runners pré-compilados e assinados **não** compilam e não precisam de exceção de build. |
| **Bancos SQLite de memória e telemetria** | `<projectRoot>\.arestrix\memory\` | `<projectRoot>/.arestrix/memory/` | Arquivos SQLite `.db`, `-wal`, `-shm`. |
| **Workspace confinado dos agentes** | `<projectRoot>\workspace\` | `<projectRoot>/workspace/` | Área confinada de leitura/escrita dos agentes do pipeline. |
| **Saída do runner exportado** | `<projectRoot>\dist\runner\` | `<projectRoot>/dist/runner/` | Diretório padrão de `Exportar Runner Independente`. |
| **Gerenciador de Credenciais (DPAPI)** | Cofre do Windows (`Arestrix/<nome>`) | N/A | Criptografado via DPAPI do SO; nunca gravado em arquivos de projeto. |

---

## 7. Checklist Recomendado de Implantação Corporativa

1. **Compilar no CI:** Compile o Arestrix com `-DARESTRIX_ENABLE_HARDENING=ON`, `-DARESTRIX_REPRODUCIBLE_BUILD=ON` e `-DARESTRIX_SIGN_BINARIES=ON` usando o certificado corporativo.
2. **Empacotar e Assinar o MSI:** Execute `cpack --config build/CPackConfig.cmake -G WIX -B release` e assine o `.msi` gerado.
3. **Configurar AppLocker / WDAC:** Crie uma **regra de Publicador** confiando na CA interna de assinatura de código (preferível a exclusões amplas por pasta).
4. **Separar Anéis de Engenharia e Usuários Finais:**
   - **Estações de engenharia:** Instale o Arestrix Studio + MSVC Build Tools (para desenhar e compilar pipelines).
   - **Estações de usuários finais:** Distribua apenas o **MSI/MSIX assinado do Runner Independente** via Intune/SCCM/GPO — sem compilador, sem Studio e sem diretório de compilação local.
5. **Forçar o AI Gateway (opcional):** Implante o `arestrix-gateway` atrás de um reverse proxy TLS interno e distribua `ARESTRIX_AI_GATEWAY_URL`, `ARESTRIX_REQUIRE_AI_GATEWAY=1` e `ARESTRIX_AI_GATEWAY_POLICY=locked` por GPO/MDM.
6. **Auditar Hashes e SBOM:** Armazene `release/SHA256SUMS`, `release/SBOM.json` e o `SHA256SUMS` + `runner_manifest.json.sig` de cada runner no repositório de artefatos da empresa.

---

## Documentação Relacionada

- [Gate de release e artefatos](docs/pt-BR/release.md) — validação de release, pacote portátil, Inno Setup e `.deb`.
- [Modelo de segurança e governança](docs/security/governance.md) — núcleo zero-segredo, sandboxing e limites do modelo de ameaça.
- [Guia operacional do AI Gateway](CppCore/gateway/README.md) — chaves virtuais, orçamentos e métricas Prometheus.
- [Política de privacidade](PRIVACY.pt-BR.md) — armazenamento local-first e transparência de rede.
