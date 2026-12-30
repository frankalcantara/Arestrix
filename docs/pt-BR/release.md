# Gate de release e artefatos

> **Fase 5A/5B1/5B2.** Esta é a camada de validação reproduzível antes do empacotamento.
> O instalador Windows em Inno Setup e o pacote Debian Linux estão implementados; o tarball portátil
> e o `.deb` foram gerados e validados em Ubuntu 24.04 (WSL2) em 2026-11-13. Validação em máquina
> limpa Windows, AppImage e catálogo remoto assinado continuam pendentes; veja o [roadmap](roadmap.md).

## 1. Prepare uma árvore limpa

Artefatos de release devem vir de um commit revisado:

```bash
git status --porcelain
git switch main
git pull --ff-only
```

O gate recusa árvore suja por padrão. `--allow-dirty` existe apenas para ensaio local e registra
`"dirty": true` no manifesto.

## 2. Rode o gate

Windows:

```powershell
py scripts/release_check.py
```

Linux/macOS:

```bash
python3 scripts/release_check.py
```

O gate executa a sequência canônica `CppCore/dev.py --full --e2e`:

- build do frontend (`tsc` + Vite);
- build nativo C++20 com hardening;
- CTest;
- Vitest;
- verificações de versão, ativos locais, segredos e licenças de terceiros;
- smoke test HTTP do gateway;
- E2E do tutorial e dos exemplos.

Use `--skip-e2e` apenas para um ensaio mais rápido. Um gate de produção deve incluir E2E.

## 3. Inspecione a pasta gerada

```text
release/
  release-report.json       etapas, códigos de saída, durações e status
  release-manifest.json     versão, commit, plataforma e hashes dos artefatos
  SHA256SUMS                linhas padrão "hash  caminho"
  SBOM.json                 submodules nativos e componentes npm
```

Verifique um download manualmente:

```powershell
Get-FileHash build\arestrix.exe -Algorithm SHA256
```

```bash
sha256sum -c release/SHA256SUMS
```

O manifesto é gerado a partir dos arquivos reais em disco. Ele nunca lê chaves de API, segredos de
projeto ou dados de usuário.

## 3.1 Pacote portátil (fase 5B1)

Depois que o manifesto de release existir, gere a distribuição portátil:

```powershell
py scripts/package_release.py
```

```bash
python3 scripts/package_release.py
```

O script monta exatamente o layout esperado pelo Studio e pelo compilador de pipelines:

```text
arestrix(.exe), arestrix-cli(.exe), arestrix-gateway(.exe), arestrix-memory(.exe)
dist/                         UI compilada do Studio
CppCore/src/                  headers/fontes usados pelos pipelines gerados
CppCore/runtime/              catálogo e manifesto do runtime local
runtime/lib/                  biblioteca arestrix_core
third_party/taskflow/         headers do Taskflow
third_party/simdjson/         headers do simdjson
examples/, docs/              exemplos e documentação
.agents/skills/               skills de desenvolvimento (Arestrix Skill Guard)
package-manifest.json         hashes dos arquivos
SHA256SUMS                    checksums do pacote
SBOM.json                     inventário de componentes
```

Ele executa `arestrix-cli version` e `arestrix-cli project validate` em um exemplo antes de arquivar.
Árvore limpa é exigida por padrão.

O arquivo gerado é `release/arestrix-<version>-<platform>-<arch>.zip` no Windows ou `.tar.gz` no
Linux/macOS; no Linux, `--format both` cria o tarball e o `.deb`. O pacote portátil **não** inclui
MSVC/GCC. Para compilar pipelines no destino ainda é necessário um compilador C++20 e o Visual C++
Redistributable no Windows.

No Linux, o pacote `arestrix-<versão>-linux-x64.tar.gz` foi gerado, verificado com
`sha256sum -c`, extraído em `/tmp` e validado fora do checkout com `arestrix-cli version`,
`project validate` em `examples/01-svg-agente` e checagem de `SHA256SUMS` (Ubuntu 24.04/WSL2,
2026-11-13). A janela do Studio exige GTK 3 e WebKitGTK 4.1; no Linux ela tenta o WebView
primeiro e usa o navegador padrão como fallback quando essas bibliotecas não estão presentes.
CLI, gateway e runtime local em CPU funcionam sem essas bibliotecas.

## 3.2 Deploy portátil automatizado (Windows)

O `.github/workflows/deploy.yml` compila e publica o pacote portátil pelo GitHub Actions:

- um push para a `main` atualiza o pré-release contínuo
  [`latest`](https://github.com/frankalcantara/Arestrix/releases/tag/latest);
- o push de uma tag `v*` publica ou atualiza um release estável daquela tag;
- a execução manual segue a branch/tag selecionada.

A pasta de staging grava `skill-policy-version.txt`. No upgrade, o instalador compara o arquivo com o da instalação anterior e mostra um aviso quando a política de skills mudou; em seguida, o Studio abre o modal de revalidação das skills importadas.

O workflow roda o gate canônico (`release_check.py --skip-e2e`), gera o ZIP e o instalador Inno Setup
com `package_release.py --installer`, e anexa ao release o arquivo, `.zip.sha256`, `*-setup.exe`,
`*-setup.exe.sha256`, `SHA256SUMS`, `SBOM.json`, `release-manifest.json` e `release-report.json`. A
pasta extraída roda em qualquer diretório (`start-arestrix.bat`); não é necessário um checkout de
desenvolvimento.

Pull requests rodam o gate de pré-merge no `.github/workflows/ci.yml`: quality/checks estáticos,
Vitest + build do Studio, CTest nativo no Windows e build/CTest/empacotamento `.deb` no Linux. Os
seis jobs (`quality`, `frontend`, `native-windows`, `native-linux`, `lockfile` e `zizmor`) são
required status checks na `main`, e o Dependabot mantém npm, GitHub Actions e submódulos Git
atualizados. Os ponteiros de submódulo só mudam por pull request revisado: o workflow semanal
`Submodule updates` compara cada gitlink com o branch do upstream e abre o
`chore/submodule-updates` (veja [`../../.github/AUTOMATION.md`](../../.github/AUTOMATION.md)).

O E2E continua sendo requisito de promoção: rode o `release_check.py` completo (com E2E) em uma
árvore limpa antes de taguear um release oficial.

## 3.3 Instalador Windows (fase 5B2, Inno Setup)

O instalador Windows é gerado a partir da mesma pasta de staging do pacote portátil:

```powershell
py scripts/package_release.py --installer
```

É necessário ter o Inno Setup 6 instalado (`ISCC.exe` no `PATH`, variável `ISCC` apontando para ele
ou instalação padrão em `Program Files\Inno Setup 6`). A saída é
`release/arestrix-<versão>-windows-x64-setup.exe`, com sidecar `.sha256`.

O instalador:

- instala por usuário em `%LOCALAPPDATA%\Programs\Arestrix`, mas uma instalação existente mantém o
  diretório/tarefas anteriores no upgrade (`AppId` estável, `UsePreviousAppDir`, `UsePreviousTasks`);
- cria atalhos no Menu Iniciar e **na Área de Trabalho por padrão**; o atalho de desktop pode ser
  desmarcado no assistente e instalações silenciosas podem ignorá-lo com `/MERGETASKS="!desktopicon"`;
- nunca grava nem apaga as pastas de projetos do usuário; o upgrade substitui apenas arquivos da
  aplicação e preserva projetos, workspaces, logs, modelos e runtimes baixados;
- aparece em **Aplicativos e recursos** e registra uma entrada `App Paths` para o `arestrix.exe`;
- verifica o Microsoft Edge WebView2 Runtime e o Visual C++ Redistributable x64, abortando com os
  links oficiais de download quando algum estiver ausente;
- executa um preflight do ambiente e informa (sem expor valores) se há Git, identidade Git,
  credencial do GitHub (HTTPS/SSH/`gh`), MSVC Build Tools e pelo menos uma chave de API de provedor;
  itens opcionais ausentes geram um aviso e a instalação só continua após confirmação; instalações
  silenciosas gravam o relatório no log do setup em vez de bloquear;
- aceita `/PREFLIGHT=1` para forçar o relatório do ambiente mesmo quando tudo está configurado;
- inclui os mesmos binários, UI, runtime, exemplos, documentação e manifestos do pacote portátil;
- é assinado automaticamente quando `ARESTRIX_SIGN_PFX`/`ARESTRIX_SIGN_PFX_PASSWORD` ou
  `ARESTRIX_SIGN_THUMBPRINT` estiverem definidos (as mesmas variáveis do `sign-windows.ps1`).

A validação local em Windows 11 x64 cobriu o preflight do ambiente (todos os itens opcionais
detectados), instalação silenciosa com relatório no log do setup, atalho de desktop padrão e sua
exclusão com `/MERGETASKS="!desktopicon"`, atalhos do Menu Iniciar, registro em `App Paths`, upgrade
sobre a instalação anterior preservando arquivos/projetos do usuário e desinstalação completa.
Instalação em máquina limpa e Intune/SCCM ainda estão pendentes; o instalador é incluído
no release, mas ainda não é um artefato de release totalmente validado.

## 3.4 Pacote Debian (fase 5B2 Linux)

No Linux, o pacote Debian é gerado a partir da mesma pasta de staging:

```bash
python3 scripts/package_release.py --format deb
# ou, junto com o tarball:
python3 scripts/package_release.py --format both
```

A saída é `release/arestrix_<versão>_amd64.deb` (versões pré-release trocam `-` por `~`, como manda
a convenção Debian), com sidecar `.sha256`. O pacote:

- instala o layout portátil em `/usr/lib/arestrix` (Studio, CLI, gateway, memória, UI, runtime,
  exemplos, headers e documentação);
- cria symlinks `arestrix`, `arestrix-cli`, `arestrix-gateway` e `arestrix-memory` em `/usr/bin`;
- adiciona `/usr/share/applications/arestrix.desktop` e ícones hicolor de 16 a 256 px;
- instala `copyright`, `changelog.Debian.gz` e links para README, CHANGELOG e SBOM em
  `/usr/share/doc/arestrix`;
- declara `Depends: libc6 (>= 2.38), libstdc++6 (>= 13), libgcc-s1` e recomenda
  `libgtk-3-0t64 | libgtk-3-0`, `libwebkit2gtk-4.1-0` e `g++ | clang`. O empacotador lê os símbolos
  GLIBC/GLIBCXX dos binários e recusa gerar o pacote se o `control` declarar menos do que eles
  exigem.

Instalação local:

```bash
sudo apt install ./release/arestrix_2.10.0_amd64.deb
arestrix-cli version
```

No CI, o job `native-linux` compila o frontend, gera o manifesto e roda o mesmo empacotamento em
cada pull request. A validação local cobre `dpkg-deb --info`, `dpkg-deb -x`, execução de
`arestrix-cli`/`arestrix-memory` e `project validate` na árvore extraída, conferência dos symlinks e
`desktop-file-validate`. A instalação real com `apt`/`dpkg` em máquina limpa e o AppImage ainda estão
pendentes.

## 4. Assinatura corporativa, CPack WiX MSI e implantação interna

O release automatizado publica artefatos sem assinatura. Organizações que compilam e distribuem o Arestrix ou runners independentes internamente podem usar os ganchos opcionais sem alterar o repositório:

- **Gancho de assinatura `POST_BUILD` no CMake:** configure com `-DARESTRIX_SIGN_BINARIES=ON` (ou `python CppCore/dev.py --no-run --sign`) e defina `ARESTRIX_SIGN_THUMBPRINT` ou `ARESTRIX_SIGN_PFX` (+ `ARESTRIX_SIGN_PFX_PASSWORD` exclusivamente por variável de ambiente) e `ARESTRIX_SIGN_TIMESTAMP_URL` RFC 3161 opcional (ou `NONE` para redes isoladas).
- **Instalador MSI via CPack + WiX:** após compilar o frontend e os alvos nativos, execute `cpack --config build/CPackConfig.cmake -G WIX -B release` para gerar um `.msi` compatível com Intune, SCCM e Active Directory GPO.
- **Script de assinatura em lote:** depois do gate aprovado, assine executáveis ou pacotes MSI/MSIX com um certificado corporativo local:

```powershell
$env:ARESTRIX_SIGN_PFX = "C:\secrets\arestrix.pfx"
$env:ARESTRIX_SIGN_PFX_PASSWORD = "..."
$env:ARESTRIX_SIGN_TIMESTAMP_URL = "http://timestamp.digicert.com" # ou TSA RFC 3161 interno
pwsh scripts/sign-windows.ps1
```

Como alternativa, use `ARESTRIX_SIGN_THUMBPRINT` para um certificado instalado em `My` (adicione `-MachineStore` para `LocalMachine\My`). O script cobre `arestrix.exe`, `arestrix-cli.exe`, `arestrix-gateway.exe`, `arestrix-memory.exe`, `arestrix-mcp-biblioteca.exe`, `-RuntimePath` opcional ou listas explícitas via `-Path` (incluindo runners gerados e pacotes `.msi`).

Veja o [Guia de Implantação Corporativa](../../DEPLOYMENT.pt-BR.md) completo para metadados `VERSIONINFO`/`asInvoker`, builds reproduzíveis, matriz de portas de firewall, caminhos AppLocker/WDAC e exemplos de implantação silenciosa com `msiexec`.

## 5. Fora da fase 5A

- Instalador Windows Inno Setup implementado (5B2 parcial; validação em máquina limpa, upgrade,
  uninstall, instalação silenciosa e Intune/SCCM ainda pendentes), pacote Linux portátil em
  `.tar.gz` e pacote Debian `.deb` validados; AppImage não implementado.
- E2E no caminho automatizado de release e matriz de CI no macOS.
- Catálogo remoto assinado (Ed25519/minisign) e hospedagem.

Essas são as próximas fatias da fase 5.
