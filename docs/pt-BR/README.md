# Documentação do Arestrix — Português

[English](../en/README.md) · [Toda a documentação](../README.md)

> **Aplica-se a:** Arestrix 2.7 (`2.7.0`) · Última revisão: 2026-11-10

## Trilha de aprendizado

1. [Primeiros passos](primeiros-passos.md) — requisitos, build, chaves de API e a primeira execução.
2. [Arquitetura](arquitetura.md) — Studio, engine, WebUI e o caminho do grafo ao C++.
3. [Grafo e vértices](grafo-e-vertices.md) — tipos de vértice, arestas, validação e ciclos de feedback.
4. [Agentes e execução](agentes-e-execucao.md) — laço de ferramentas, sandboxes, telemetria e execução em lote.
5. [Workspaces, memória, skills e MCP](workspaces-memoria-skills-mcp.md) - contexto persistente e integrações.
6. [Como funciona a memória](como-funciona-a-memoria.md) - ciclo completo, embeddings, estado de continuação, playbooks, workspace e instituição.
7. [Interface](interface.md) - ribbon, backstage, controles do canvas e atalhos.
8. [Trilhas e junção](trilhas-e-juncao.md) - caminhos independentes, conflito de escrita e junção avaliada pelo Assistente.

## Referência

- [`arestrix-cli`](arestrix-cli.md) — execução sem interface para CI, servidores e scripts.
- [Desenvolvimento](desenvolvimento.md) — mapa do repositório, hardening, testes e política de terceiros.
- [Gate de release e artefatos](release.md) — validação reproduzível, manifesto SHA-256 e SBOM.
- [Implantação corporativa](../../DEPLOYMENT.pt-BR.md) — ganchos opcionais de assinatura no CMake, metadados `VERSIONINFO`/`asInvoker`, build reproduzível, CPack WiX MSI, portas e caminhos AppLocker/WDAC.
- [Marca](marca.md) — uso do logotipo, paleta e tipografia.
- [Documentation in English](../en/README.md) — os mesmos guias em inglês.

## Operação

- [Roadmap e limitações conhecidas](roadmap.md) - escopo entregue, lacunas e próximos passos.
- [Plano de testes de release 2.8](../quality/release-test-plan.md) - matriz atual, evidências e critérios de aceite pendentes.
- [Estratégia de testes da memória v1](../quality/memory-v1-test-strategy.md) - camadas, matriz, Gates e evidências.
- [Estratégia de merge da memória v1](../quality/memory-v1-merge-strategy.md) - trem de PRs e rollback.
- [Resultados dos testes de memória](resultados-testes-memoria.md) - linha de base, regressão E20, A/B live de paridade e valor, gate e interruptores avançados, com limitações e evidências.
- [Registro de auditoria de testes](../quality/test-audit-log.md)
- [Revisão das referências de skills](../quality/skill-reference-review.md)
- [Modelo de segurança e governança](../security/governance.md)
- [Avisos de dependências](../security/dependency-advisories.md)
- [Política de segurança](../../SECURITY.md)
- [Contribuição](../../CONTRIBUTING.md)

## Tutoriais e produtos

- [Tutorial do agente SVG](tutorials/svg-agent.md) — passo a passo completo, do grafo à entrega.
- [Exemplos](../../examples/README.pt-BR.md) - treze projetos executáveis (o de pesquisa web usa Keenable).
- [Galeria de recursos](../product/showcase.md) — capturas do Studio, compilador, runner e governança.
- [Comparativo](../product/comparison.md) — diferenças em relação a outras abordagens de orquestração.
