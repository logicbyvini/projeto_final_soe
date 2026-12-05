# 7. Relatório de encerramento do projeto

## 7.1. Resumo executivo

O projeto desenvolveu um protótipo de **Driver Drowsiness & Distraction Detection System (DMS)**, denominado SOE, destinado à identificação de sinais de sonolência do motorista por meio de processamento de imagens. A unidade embarcada é uma Raspberry Pi 3 Model B conectada à câmera USB SmartCam S600. O sistema captura imagens, localiza o rosto e estima o estado dos olhos, aplica uma máquina de estados temporizada e aciona um alerta sonoro local por meio do GPIO17.

O hardware do alerta utiliza um buzzer passivo de dois terminais, transistor BC547 e resistor de base de 1 kΩ. O software foi desenvolvido em C e C++, com OpenCV, captura V4L2 e threads independentes para captura, processamento, acionamento do buzzer e telemetria.

A versão consolidada para os ensaios finais é a **Visao_SOE_v4.2**. Nela, o reconhecimento facial combina cascatas Haar frontal e de perfil, enquanto a classificação ocular pode utilizar landmarks LBF de 68 pontos e cálculo EAR individual por olho. Os parâmetros operacionais usados no ensaio final relatado foram fechamento de 2.000 ms, confirmação de reabertura de 450 ms, limiar de fechamento de 78% da referência EAR e limiar de abertura de 82% da referência.

Os eventos são registrados localmente em JSON Lines e transmitidos por TCP para um servidor de monitoramento. O teste de comunicação local entre a Raspberry Pi e o notebook foi realizado. Para a etapa online, foi criada uma VM Ubuntu 24.04 LTS ARM64 na Microsoft Azure, com conectividade privada por Tailscale, receptor TCP, persistência SQLite e painel web.

As capturas do painel fornecidas pelo autor, datadas de 04/12/2026, mostram 219 registros armazenados, dos quais 74 são classificados como inícios de microsono, 74 como alertas de sono profundo e nenhum como distração. No histórico são exibidos eventos do dispositivo `DMS_001`, com método `lbf`, incluindo `MICROSONO`, `SONO_PROFUNDO` e `MICROSONO_FIM`, além dos estados do buzzer como ativado e desligado. Essas capturas documentam que o painel estava apresentando registros de telemetria. Para uma comprovação auditável de toda a cadeia de processamento, ainda é recomendável anexar também os logs do serviço TCP e uma consulta correspondente ao banco SQLite da VPS.

Também foram anexadas fotografias da bancada e da montagem do circuito do buzzer na protoboard. O vídeo demonstrativo do acionamento do buzzer, fornecido pelo autor, está referenciado por link externo do YouTube. As imagens documentam a montagem experimental e o painel; não substituem medições elétricas nem uma avaliação quantitativa de latência.

Os testes automatizados da máquina de estados, runtime e servidor passaram no ambiente de desenvolvimento. Os ensaios práticos relatados indicaram melhora da detecção diagonal e melhora no desligamento do buzzer após a reabertura dos olhos, com pequeno atraso. A validação quantitativa da precisão do EAR na posição diagonal e a confirmação correlacionada entre evento físico, log do servidor e registro SQLite permanecem como limitações.

## 7.2. Discussão de resultados

O desenvolvimento demonstrou a viabilidade de executar, na Raspberry Pi 3 Model B, a captura de vídeo, a detecção facial, a classificação temporal de fechamento ocular, o acionamento de um buzzer e a geração de eventos de telemetria.

A evolução entre as versões foi necessária principalmente por duas dificuldades práticas: a posição diagonal e elevada da câmera, que reduziu a estabilidade da detecção ocular, e a transição de olho fechado para olho aberto, que inicialmente mantinha o buzzer acionado por mais tempo do que o desejado.

Na V4.2, foram utilizados EAR individual por olho, calibração independente, seleção mais estável do olho de referência e limiares proporcionais à referência calibrada. O usuário relatou melhora da detecção diagonal. A confirmação de abertura foi ajustada para 450 ms e três quadros abertos, com `--ear-open-ratio 0.82`; após esse ajuste, o usuário relatou que o buzzer passou a parar quando os olhos reabrem, com pequeno atraso.

As capturas do dashboard acrescentam evidência da etapa de monitoramento remoto: na visão geral, o painel apresenta 219 eventos, 74 microsonos, 74 alertas de sono profundo e zero distrações; no histórico, aparecem registros `DMS_001` pelo método `lbf`, com eventos de início e fim e indicação do buzzer ativado/desligado. As fotografias anexadas registram a bancada de ensaio e a montagem do circuito na protoboard. O vídeo do acionamento é disponibilizado por link externo do YouTube, conforme fornecido pelo autor.

Esses resultados devem ser interpretados como validação funcional de protótipo. As capturas comprovam que o painel apresentava os registros mostrados no momento da captura, mas não substituem os logs do serviço TCP e a consulta do SQLite para rastrear individualmente a origem de cada evento. Da mesma forma, as fotografias documentam a montagem experimental, mas não permitem verificar sozinhas o pinout do transistor, a continuidade elétrica ou os valores medidos no circuito. O modelo LBF clássico não foi treinado especificamente para câmeras elevadas a 45°, e a calibração não corrige landmarks posicionados incorretamente. Para uma avaliação quantitativa completa, ainda devem ser coletadas amostras de EAR com olhos abertos e fechados, em diferentes poses e condições de iluminação.

### 7.2.1. Planejado x realizado

| **Item** | **Planejado** | **Realizado** |
|:------:|-----------------|---------------|
| Objetivos | Detectar sinais de sonolência, gerar alerta sonoro local e transmitir eventos para monitoramento remoto. | O protótipo executa captura V4L2, detecção facial, máquina de estados, geração de eventos e comunicação TCP. As capturas de 04/12/2026 mostram o dashboard com 219 registros e histórico de eventos `DMS_001` pelo método `lbf`. O usuário relatou melhora da detecção diagonal e do desligamento do buzzer após a reabertura. A rastreabilidade ponta a ponta de eventos individuais ainda pode ser reforçada com logs do servidor e consulta ao SQLite. |
| Prazos | O plano de integração registrava como meta inicial 29/11/2026. | Os testes locais e automatizados foram realizados. A preparação da VM Azure e os ajustes da V4.2 continuaram até 02/12/2026. A meta inicial foi ultrapassada para as etapas que ainda dependem de comprovação online e evidências finais. |
| Orçamento | Utilizar Raspberry Pi, câmera, componentes eletrônicos e infraestrutura de hospedagem, conforme disponibilidade e orçamento do projeto. | Não foram fornecidos valores consolidados de aquisição, consumo ou hospedagem. A VM foi criada na Microsoft Azure; os custos efetivos devem ser conferidos no portal da assinatura. Portanto, não é possível apresentar uma comparação financeira quantitativa. |
| Escopo | Desenvolver um protótipo embarcado com detecção de sonolência, buzzer e telemetria; preparar servidor e painel para monitoramento remoto. | O protótipo embarcado e a comunicação TCP foram realizados. As capturas fornecidas mostram o painel Azure exibindo registros de telemetria e histórico de eventos. O servidor de produção, SQLite e painel foram preparados e testados automaticamente. A fila persistente no cliente, o envio de `event_id` e a leitura de ACK no cliente C permanecem como itens pendentes; a correlação auditável entre um ensaio físico específico e seu registro no banco também deve ser documentada. |

### 7.2.2. Lições aprendidas

1. **A posição da câmera influencia diretamente o reconhecimento ocular.** A detecção facial frontal não garante o mesmo desempenho quando a câmera está elevada e posicionada na diagonal.
2. **Localizar o rosto não é o mesmo que classificar corretamente o olho.** É necessário verificar a posição dos landmarks da pálpebra e a separação entre os valores EAR de olhos abertos e fechados.
3. **A calibração precisa refletir a posição real de instalação.** O motorista deve permanecer na postura normal de direção durante a coleta da referência ocular.
4. **A máquina de estados deve considerar confirmação temporal.** A confirmação de reabertura de 450 ms e três quadros reduz desligamentos causados por uma detecção isolada.
5. **A simulação não substitui o ensaio físico.** O parâmetro `--sim` permite testar a lógica sem acionar o GPIO; por isso, os resultados simulados devem ser separados dos ensaios com buzzer conectado.
6. **A comunicação local e a comunicação online são etapas diferentes.** O teste TCP entre Raspberry e notebook não comprova, por si só, que o evento foi armazenado na VPS.
7. **A fila em memória possui limitação de confiabilidade.** Para sobreviver a reinicializações e quedas de energia, o cliente precisa de fila persistente e confirmação de recebimento (ACK).
8. **A documentação deve distinguir taxa solicitada e taxa medida.** A câmera foi configurada para 30 FPS, mas a execução apresentou taxas variáveis e descarte de quadros.

### 7.2.3. Recomendações para projetos futuros

- Avaliar a câmera na posição definitiva, mantendo pelo menos um olho claramente visível durante a postura normal de direção.
- Registrar valores de EAR aberto e fechado, baseline, limiares, olho selecionado, yaw e taxa de quadros em cada ensaio.
- Comparar o LBF com modelos de landmarks treinados para poses oblíquas e câmeras elevadas.
- Realizar ensaios com diferentes usuários, óculos, iluminação diurna/noturna e pequenas rotações da cabeça.
- Medir a latência entre a reabertura ocular confirmada e o desligamento físico do buzzer.
- Revalidar a ligação do buzzer passivo, transistor BC547, resistor de base e GPIO17, documentando a montagem final.
- Implementar no cliente C uma fila persistente, identificador único por evento (`event_id`), leitura de ACK e reenvio após reconexão.
- Complementar as capturas do dashboard já anexadas com logs do serviço TCP e consulta ao SQLite, correlacionando um evento específico enviado pela Raspberry com sua exibição no painel autenticado.
- Restringir o acesso ao servidor pela rede privada Tailscale, manter as portas de telemetria fora da exposição pública e proteger credenciais e arquivos de configuração.
- Executar testes prolongados de estabilidade, consumo de memória, temperatura e taxa de quadros na Raspberry Pi 3 Model B.
- Definir uma licença de software antes de autorizar a reutilização pública do código.

### 7.2.4. Questões em aberto

1. **Validação quantitativa do EAR na diagonal:** ainda é necessário preservar logs com valores de EAR de olhos abertos e fechados e comprovar que os limiares separam os dois estados de forma consistente.
2. **Generalização entre usuários:** a calibração foi ajustada para a posição de instalação e precisa ser repetida com diferentes características faciais e condições de uso.
3. **Desempenho sustentado:** a taxa real de processamento varia na Raspberry Pi 3 Model B; ainda é necessário um ensaio prolongado na configuração final.
4. **Comprovação do buzzer físico:** foram anexadas fotografias da bancada e da montagem na protoboard, além do link para o vídeo demonstrativo informado pelo autor. Ainda é recomendável anexar uma medição elétrica ou um registro temporal do acionamento/desligamento, e confirmar documentalmente que o ensaio foi executado sem `--sim`.
5. **Integração online ponta a ponta:** as capturas anexadas mostram o dashboard com 219 registros e histórico de eventos `DMS_001` pelo método `lbf`, o que documenta a apresentação de telemetria no painel. Para rastreabilidade completa, ainda devem ser anexados o estado dos serviços Azure, log de recebimento TCP e consulta correspondente ao SQLite.
6. **Entrega confiável de telemetria:** o cliente `telemetry.c` ainda não envia `event_id` nem aguarda ACK e mantém a fila em RAM. A recuperação após reboot não está garantida.
7. **Inicialização automática:** os arquivos systemd estão preparados, mas a execução após reinicialização da Raspberry e da VPS precisa ser comprovada.
8. **Custos da infraestrutura:** os custos efetivos da VM e dos serviços Azure precisam ser conferidos na assinatura utilizada.
9. **Aprovação formal:** a aprovação do orientador e a revisão final dos responsáveis devem ser registradas separadamente dos resultados técnicos.

### 7.2.5. Evidências visuais e audiovisuais

As evidências a seguir correspondem aos arquivos originais fornecidos pelo autor nesta conversa, copiados para `docs/assets/` sem recriação, recorte, recompressão ou substituição por imagens ilustrativas. Elas registram a interface de monitoramento, o histórico de eventos e a montagem experimental do circuito de acionamento do buzzer. As capturas do dashboard foram realizadas em 04/12/2026.

#### 7.2.5.1. Dashboard de monitoramento

A Figura 7.1 apresenta a visão geral do painel SOE. No momento da captura, eram exibidos 219 eventos armazenados, 74 inícios de episódios de microsono, 74 alertas de sono profundo e nenhum evento de distração. Esses números representam o conteúdo do banco apresentado pelo painel no instante da captura, e não uma taxa de acerto do detector.

![Figura 7.1 – Visão geral do dashboard SOE, com os indicadores agregados apresentados em 04/12/2026.](assets/dashboard_visao_geral_2026-12-04.png)

*Fonte: captura de tela original fornecida pelo autor, em 04 dez. 2026.*

A Figura 7.2 apresenta a tabela de histórico. São visíveis registros do dispositivo `DMS_001`, identificados pelo método `lbf`, com eventos `MICROSONO`, `SONO_PROFUNDO` e `MICROSONO_FIM`. A coluna “Buzzer” registra os estados “Ativado” e “Desligado”, e a duração dos eventos é apresentada em segundos. A interface informa a exibição de até 100 registros no histórico.

![Figura 7.2 – Histórico de eventos do dashboard, com identificação do dispositivo, tipo de evento, duração, estado do buzzer e método.](assets/dashboard_historico_2026-12-04.png)

*Fonte: captura de tela original fornecida pelo autor, em 04 dez. 2026.*

As capturas documentam a apresentação dos registros no painel web. Para demonstrar de forma rastreável a cadeia completa, recomenda-se manter junto às evidências o log do serviço TCP e a consulta ao banco SQLite referentes ao mesmo período.

#### 7.2.5.2. Montagem experimental do buzzer

A Figura 7.3 mostra a visão geral da bancada utilizada nos ensaios do circuito, com instrumentos de laboratório, fonte de alimentação e protoboard. A Figura 7.4 apresenta uma vista aproximada da montagem na protoboard, incluindo o buzzer e as interligações utilizadas no ensaio.

![Figura 7.3 – Visão geral da bancada de ensaio do circuito de acionamento do buzzer.](assets/bancada_teste_buzzer.webp)

*Fonte: fotografia original fornecida pelo autor.*

![Figura 7.4 – Detalhe da montagem experimental do buzzer na protoboard.](assets/montagem_buzzer_protoboard.webp)

*Fonte: fotografia original fornecida pelo autor.*

A montagem do projeto utiliza buzzer passivo de dois terminais, transistor BC547 e resistor de 1 kΩ entre o GPIO17 e a base do transistor, conforme a configuração descrita no desenvolvimento do protótipo. As fotografias registram a montagem física utilizada nos ensaios, mas não permitem, isoladamente, confirmar a pinagem do transistor, a continuidade de cada conexão ou os valores elétricos efetivamente medidos. Por esse motivo, a validação elétrica deve ser complementada pelo esquema do circuito e, quando disponível, por medições de tensão/corrente.

#### 7.2.5.3. Registro audiovisual do acionamento

Como evidência complementar, o autor disponibilizou um vídeo demonstrativo do acionamento do buzzer durante os testes do projeto:

**Vídeo 7.1 – Demonstração do acionamento do buzzer:** [assistir ao vídeo no YouTube](https://youtu.be/XqTcxBSKrBc).

*Fonte: vídeo disponibilizado pelo autor. O arquivo audiovisual permanece hospedado no YouTube; este relatório registra o link de acesso, não uma cópia local do vídeo.*

## 7.3. Conclusões

O projeto resultou em um protótipo funcional de monitoramento de sonolência do motorista, integrando Raspberry Pi 3 Model B, câmera SmartCam S600, processamento de imagem com OpenCV, máquina de estados temporizada, buzzer passivo e transmissão de eventos por TCP.

Os ensaios permitiram ajustar a detecção para uma câmera instalada aproximadamente a 45° na diagonal e acima da altura dos olhos. Na V4.2, a calibração individual por olho e os limiares de EAR foram ajustados, e o usuário relatou melhora na detecção diagonal. A confirmação de reabertura de 450 ms também melhorou o desligamento do buzzer após a abertura dos olhos, embora permaneça um pequeno atraso.

Os testes automatizados da máquina de estados, runtime e servidor foram aprovados no ambiente de desenvolvimento. A comunicação TCP local foi comprovada. Também foi criada uma VM Ubuntu ARM64 na Microsoft Azure e preparada a arquitetura de servidor privado com Tailscale, receptor TCP, SQLite e painel web. As capturas do dashboard anexadas documentam a apresentação de 219 registros, incluindo eventos `DMS_001` pelo método `lbf`, com indicação dos estados do buzzer. As fotografias da bancada e da protoboard, juntamente com o vídeo externo fornecido pelo autor, complementam a documentação do acionamento sonoro físico.

Apesar desses resultados, a validação quantitativa da precisão ocular na diagonal ainda precisa de evidências numéricas de EAR aberto/fechado. As capturas do painel demonstram a apresentação de registros, mas a rastreabilidade de um evento específico pode ser reforçada com o log do receptor TCP e a consulta correspondente ao SQLite. A fila persistente e o ACK no cliente embarcado também permanecem como melhorias necessárias para garantir maior confiabilidade da telemetria.

Assim, conclui-se que os objetivos centrais do protótipo embarcado foram alcançados em nível funcional e experimental, com evidências visuais do monitoramento remoto e da montagem do circuito de alerta. Permanecem limitações relacionadas à validação quantitativa do reconhecimento ocular, à documentação elétrica detalhada e à confiabilidade da entrega após falhas de energia ou reinicializações. O sistema deve ser apresentado como protótipo acadêmico, não como dispositivo automotivo certificado ou substituto de medidas de segurança do veículo.
