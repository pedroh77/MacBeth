# CPU e cadência de apresentação em Fallout New Vegas

## Resultado de 17 de dezembro de 2026

Na Strip, a opção experimental `FNV_REFRESH_CADENCE=1` regularizou a apresentação
a 60 FPS sem Frame Generation (FG). A mediana do tempo entre o hook e a exibição
subiu de 7,18 para 25,07 ms. A opção fica desligada por padrão. O ganho de
desempenho bruto do novo dispatch ficou dentro da variação entre execuções.

| Limite e FG | FPS do jogo antes → depois | P95 apresentado (ms) | P99 apresentado (ms) | CPU média (ms) | Atrasados (%) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 60 sem FG, cadência ligada no candidato | 59,86 → 60,00 | 26,40 → 16,67 | 35,13 → 16,67 | 11,07 → 10,57 | 5,67 → 0,00 |
| 60 com FG | 29,81 → 29,94 | 16,67 → 16,67 | 16,67 → 16,67 | 11,45 → 11,58 | 0,42 → 0,21 |
| 120 sem FG | 94,35 → 94,61 | 16,47 → 17,29 | 22,53 → 21,98 | 9,99 → 10,02 | 0,83 → 0,41 |
| 120 com FG | 30,00 → 30,00 | 16,67 → 16,67 | 16,67 → 16,67 | 11,38 → 11,53 | 0,00 → 0,00 |

Valores são medianas das três execuções de cada versão. A 120 sem FG, o
P95 do candidato variou de 12,01 a 18,64 ms. A mediana de quadros sem
exibição subiu de 18 para 28 em oito segundos. Com FG, ambos os limites
entregaram cerca de 30 quadros reais e 30 sintéticos por segundo.
O painel interno de 60 Hz não permite validar 120 Hz físicos. Os timestamps
de apresentação do Metal podem indicar mais de 60 FPS com VSync desligado.

## Método

- MacBook Air M1, 8 GB, macOS 27.3. Referência MacBeth `fca6c9f` com
  liveness, mtld3d p5, sem ReShade e sem call trace. As duas versões usaram
  o mesmo C gerado e `-O1`. O candidato incluiu o novo caminho de dispatch.
- Save 24 na Strip, câmera parada de frente para uma porta, janela visível
  sem capturar foco, renderização a 1088 × 680 e saída a 1280 × 800.
  VSync desligado, `FNV_LSFG=0` ou `5` com MetalFX. GameData e perfil
  em clones APFS. Cada execução iniciou um processo e recarregou o save.
- Ordem A/B/B/A/A/B por configuração, três segundos de aquecimento e oito
  de medição a partir do primeiro buffer SceneFX. As capturas de textura
  ocorreram em seguida. O controlador encerrou cada processo após a coleta.
  O profiler foi usado em execuções separadas. Nenhum resultado da matriz
  foi excluído por desempenho baixo.
- `visible_pacing.py` considera atrasado um intervalo acima de 1,5 período
  do menor valor entre limite e refresh, aqui 25 ms. O atraso do hook até
  a apresentação exclui a entrada e a simulação.

## CPU e código gerado

Os perfis da Strip, da casa do Doc Mitchell e do Mojave atribuem 58,9% das
amostras exclusivas do guest às 20 unidades mais quentes, com peso igual
por cena. Na Strip foram 3.644 de 4.028 amostras ativas em funções do guest
e 77 em `rt_call`. A função de dispatch agora encaminha as exceções a
`rt_call_slow` e termina o caminho comum com `br x1`. O símbolo principal
passou de 97 para 21 instruções ARM64 e deixou de alocar 48 bytes de pilha.
Parte do código migrou para a função auxiliar.

| Compilação seletiva | FPS na Strip, rodada 1 / 2 | Instruções em g_43f8d0 | Instruções em g_62c250 |
| --- | ---: | ---: | ---: |
| O1 | 94,36 / 78,09 | 1.602 | 349 |
| O2 | 93,24 / 75,73 | 1.575 | 349 |
| O3 | 89,64 / 87,25 | 1.893 | 574 |
| Os | 95,14 / 91,52 | 1.574 | 347 |

A queda da referência durante a triagem e a carga concorrente observada
impedem escolher um vencedor. Os níveis seletivos permanecem opcionais.
Marcar como provável o caminho de memória alinhada de `g_43f8d0` inverteu
desvios e manteve 1.602 instruções, 55 LDAPR e 56 DMB. O código continha
uma única instrução CNT. Não há base nessa contagem estática para estimar
um ganho com eliminação extra de flags. Foram preservadas a ordenação de
memória, as flags, o estado TLS por thread e a sincronização do mtld3d.

Na Strip, `_tlv_get_addr` e `ApiLock::enter` responderam respectivamente por
20 e 2 das 4.028 amostras ativas exclusivas. O primeiro também cobre usuários
de TLS de outras bibliotecas. Mover o último erro da thread para uma instância
de CPU exigiria preservar a semântica de chamadas aninhadas. O perfil não
justifica alterar essa interface nem a posse recursiva do lock.

## Controles de apresentação e validação visual

Com o novo dispatch e cadência desligada a 60 FPS sem FG, duas execuções
extras deram P95 de 21,47 e 19,06 ms e mediana de 10,84 e 6,82 ms do hook à
apresentação. A cadência ligada com `FNV_FRAME_LATENCY=1` deu 16,67 ms e
21,58 ms respectivamente em uma execução. O custo de latência persiste.

Comparei as seis imagens de cada configuração entre si. O SSIM mínimo entre
versões foi 0,998811 e o mínimo entre repetições da mesma versão foi 0,998641.
As capturas adicionais na casa do Doc Mitchell e no Mojave mostraram a mesma
geometria, iluminação e HUD. As imagens vêm do caminho de cópia de textura
após a medição. A captura pode forçar uma textura intermediária. A inspeção
cobre quadros estáticos, sem garantir paridade em movimento, combate ativo
ou em cada quadro sintético. A validação diferencial compara o arquivo de
registradores, incluindo flags e x87, e a faixa de memória exercitada por
64 entradas de um programa sintético com e sem a especialização de liveness.

## Experimento isolado de cache para CALLIND

Um protótipo temporário e isolado adicionou cache atômico do endereço guest e
do índice da função em três sites `CALLIND` de `g_a5dd70`. Uma execução
instrumentada separada encontrou repetição do último alvo de aproximadamente
100%, 92% e 77% nesses pontos. A comparação usou ordem A/B/B/A, limite de
120 FPS, FG e VSync desligados, Save 24, painel interno de 60 Hz, `-O1` e o
novo dispatch nas duas variantes. As quatro execuções válidas foram feitas
com condição térmica nominal.

| Variante | FPS do jogo | CPU média (ms) | P95 apresentado (ms) |
| --- | ---: | ---: | ---: |
| Sem cache | 93,19 | 10,16 | 19,33 |
| Com cache | 89,97 | 10,50 | 17,19 |
| Com cache | 88,88 | 10,51 | 18,96 |
| Sem cache | 90,65 | 10,39 | 17,38 |

As médias sem cache → com cache foram 91,92 → 89,42 FPS (-2,7%), 10,27 →
10,50 ms de CPU (+2,2%) e 18,35 → 18,07 ms para a média dos P95 por
execução. A média de quadros sem exibição por intervalo de oito segundos
passou de 33,5 para 14. Com apenas duas amostras por variante e sem ganho de
CPU, o resultado é inconclusivo para o frame pacing. O protótipo permanece
fora do produto. As quatro capturas estáticas tiveram SSIM de 0,998994 a
0,999669 entre variantes e de 0,998940 a 0,999472 entre repetições da mesma
variante.

## Teste isolado de temporização

`/usr/bin/python3 tests/postprocess_fastpath_test.py` passou isoladamente.
As médias do limitador antecipado a 60 e 120 FPS foram 16,63 e 8,35 ms. O
caminho nativo a 60 FPS ficou em 16,62 ms. Todos os casos passaram com a
tolerância original de 25%. A primeira execução falhou no caso antecipado
a 60 FPS enquanto o jogo rodava. `tests/apple_fg_test.py` também passou.

Os JSONs, logs e imagens do A/B/B/A foram guardados localmente em
`~/.codex/visualizations/2026/12/16/01a27fbd-5665-75e2-a09b-f03945e1fa06/followup`.
As saídas dos testes estão em `fastpath.log` e `fg.log` nesse diretório.

Ver [instruções de medição e seleção de unidades](../tools/bench/README.md).
