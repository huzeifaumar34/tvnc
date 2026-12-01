# Projeto: VNC Viewer para Android (uso com Termux)

> Nome: **TVNC**.
> Status: **fase 1 (v1) implementada**. O núcleo C++ é testado no PC/Termux; a parte Android ainda precisa do primeiro build em um ambiente com Android SDK/NDK.

---

## 1. Visão geral

Aplicativo Android (APK) que funciona como **cliente VNC**, escrito do zero, pensado primeiro para se conectar a um servidor VNC rodando dentro do **Termux** (normalmente `localhost:5901`), mas capaz de conectar a servidores VNC remotos.

### Objetivos
- Ter um APK próprio, leve e sem dependências proprietárias.
- Implementar o protocolo **RFB** por conta própria (sem copiar código de viewers existentes).
- Boa experiência de toque: usar uma área de trabalho Linux no celular de forma confortável.
- Integração com o Termux (atalho para iniciar o servidor).

### Não-objetivos (por enquanto)
- Ser servidor VNC (apenas cliente).
- Suporte a protocolos RDP, SPICE, NX.
- Substituir o Termux:X11 (que usa outra abordagem, sem rede).
- Publicação na Play Store (distribuição inicial por APK direto).

---

## 2. Stack tecnológica

| Camada | Tecnologia |
|---|---|
| Interface e ciclo de vida | **Kotlin** + Jetpack Compose (telas) |
| Núcleo de protocolo e decodificação | **C++17** (NDK) |
| Ponte Kotlin ↔ C++ | **JNI** |
| Renderização | **OpenGL ES 2.0** (`GLSurfaceView`) |
| Rede | Sockets POSIX (em C++) |
| Compressão | **zlib** (ZRLE), **libjpeg-turbo** (Tight, na v2) |
| Criptografia | DES próprio/mínimo (autenticação VNC); **mbedTLS** (TLS, na v3) |
| Build | Gradle + CMake |
| Testes do núcleo | Testes próprios sem dependências (`core/run_tests.sh`; rodam no Termux/PC, sem Android) |

### Configuração de build
- `minSdk`: **26** (Android 8.0)
- `compileSdk` 35, `targetSdk` 34 (evita a imposição de borda a borda do Android 15 enquanto a interface não é adaptada)
- ABIs: **arm64-v8a** (principal) e **armeabi-v7a** (32 bits). Sem x86: testes em aparelho real
- NDK: r27 ou mais novo; CMake 3.22+
- Linguagem: Kotlin 2.x, C++17

---

## 3. Arquitetura

```
┌──────────────────────────── App (Kotlin) ────────────────────────────┐
│  UI (Compose)        Sessão (ViewModel)      Armazenamento           │
│  - Lista conexões    - Estado da conexão     - Perfis (Room)         │
│  - Tela remota       - Fila de entrada       - Senhas (Keystore)     │
│  - Configurações     - Gestos → eventos      - Preferências          │
│          │                    │                                      │
│   GLSurfaceView ◄────── Renderer ◄───── buffer de pixels (direct)    │
└───────────────────────────────┬──────────────────────────────────────┘
                                │ JNI
┌───────────────────────────────▼──────────────────────────────────────┐
│                       Núcleo (C++ — "librfb")                        │
│  Conexão (socket) → Handshake → Autenticação → Init → Loop principal │
│  Decodificadores: Raw · CopyRect · ZRLE (+ Tight na v2)              │
│  Framebuffer (RGBA 32bpp) + lista de regiões sujas (dirty rects)     │
│  Envio de eventos: ponteiro, teclado, clipboard                      │
└──────────────────────────────────────────────────────────────────────┘
```

### Princípios
1. O núcleo C++ **não conhece Android**: só usa a biblioteca padrão e POSIX. Assim ele compila e é testado no Termux.
2. Kotlin cuida de tudo que é UI e ciclo de vida; C++ cuida de rede e pixels.
3. O framebuffer fica em memória nativa e é compartilhado com o Kotlin via `DirectByteBuffer` (sem cópias desnecessárias).

### Threads
| Thread | Responsabilidade |
|---|---|
| Principal (UI) | Compose, gestos, teclado |
| Rede/protocolo (C++) | Ler mensagens do servidor, decodificar, escrever eventos de entrada |
| Render (GL) | Enviar regiões sujas à textura e desenhar |

Comunicação: fila thread-safe para eventos de entrada (UI → rede) e callback "frame atualizado" (rede → render).

### Máquina de estados da conexão
```
Desconectado → Conectando → Handshake → Autenticando → Inicializando → Ativo
       ▲                                                              │
       └───────────────────────── Erro / Fim ◄────────────────────────┘
```

---

## 4. Protocolo RFB

### Versão
RFB **3.8** (aceitar 3.3 e 3.7 como fallback).

### Tipos de segurança
| Tipo | Versão |
|---|---|
| None | v1 |
| **VNC Authentication** (DES, senha até 8 caracteres) | v1 |
| VeNCrypt (TLS + senha) | v3 |

### Formato de pixel
- Cliente solicita **32 bpp, true color, RGBA** (conversão feita pelo servidor).
- Opção de 16 bpp (RGB565) na v2 para redes lentas.

### Encodings
| Encoding | Versão |
|---|---|
| Raw | v1 |
| CopyRect | v1 |
| **ZRLE** | v1 |
| Pseudo: DesktopSize | v1 |
| Pseudo: Cursor (cursor desenhado no cliente) | v1 |
| Pseudo: LastRect | v1 |
| Tight (com JPEG) | v2 |
| Pseudo: ExtendedDesktopSize (redimensionar tela remota) | v2 |
| Pseudo: ContinuousUpdates | v2 |
| Hextile (opcional) | v2 |

### Mensagens cliente → servidor
`SetPixelFormat`, `SetEncodings`, `FramebufferUpdateRequest`, `KeyEvent`, `PointerEvent`, `ClientCutText`, e (v2) `SetDesktopSize`.

### Mensagens servidor → cliente
`FramebufferUpdate`, `SetColourMapEntries` (ignorado em true color), `Bell`, `ServerCutText`.

### Estratégia de atualização
- Pedir atualização **incremental** logo após processar cada update.
- Pedir atualização completa no início e ao voltar do segundo plano.

---

## 5. Funções do app

### v1: essencial
- **Conexões salvas**: nome, host, porta, senha.
- Atalho pronto **"Termux (localhost:5901)"**.
- Conectar/desconectar, com status e mensagens de erro claras (senha errada, servidor offline, tempo esgotado).
- Visualização da tela remota com **zoom (pinça), arrastar e ajuste à tela**.
- **Entrada por toque** (ver seção 6).
- **Teclado**: teclado do Android + barra de teclas especiais (Ctrl, Alt, Shift, Super, Esc, Tab, setas, F1–F12).
- Tela cheia e rotação.
- Manter a tela do celular ligada durante a sessão (opção).
- Interface **somente em português** (textos em `res/values/strings.xml`, sem outros idiomas).

### v2: conforto
- **Clipboard compartilhado** (texto).
- **Qualidade ajustável** (cores, compressão).
- **Redimensionar a tela remota** para a resolução do celular.
- **Integração com Termux**: iniciar/parar o servidor VNC pelo app (ver seção 9).
- **Reconexão automática**.
- Encoding **Tight/JPEG**.

### v3: extras
- **TLS/VeNCrypt** e **túnel SSH**.
- Várias sessões simultâneas.
- Suporte a mouse e teclado físicos (Bluetooth/USB).
- Captura de tela (screenshot) e gravação.
- Widget/atalho na tela inicial para conectar direto.

---

## 6. Entrada: gestos e teclado

### Dois modos de ponteiro (alternáveis)
**Modo toque direto** (o cursor vai para onde você toca):

| Gesto | Ação |
|---|---|
| Toque | Clique esquerdo |
| Toque longo | Clique direito |
| Toque duplo | Duplo clique |
| Arrastar com 1 dedo | Mover cursor com botão esquerdo pressionado |
| Dois dedos arrastando | Rolagem (botões 4/5 do mouse) |
| Pinça | Zoom local |
| Dois dedos arrastando com zoom ativo | Mover a visão (pan) |

**Modo touchpad** (cursor relativo, como notebook):

| Gesto | Ação |
|---|---|
| Arrastar com 1 dedo | Mover cursor |
| Toque | Clique esquerdo |
| Toque com 2 dedos | Clique direito |
| Toque duplo e segurar | Arrastar (botão pressionado) |
| Dois dedos arrastando | Rolagem |

### Teclado
- Conversão de `KeyEvent` do Android para **keysyms X11** (tabela própria).
- Texto digitado pelo IME (inclusive acentos e emojis) enviado como keysym Unicode (`0x01000000 + codepoint`).
- Teclas modificadoras da barra são **"grudentas"** (toque 1 vez = próxima tecla; toque duplo = travada).

---

## 7. Renderização

- `GLSurfaceView` com **OpenGL ES 2.0**.
- O framebuffer remoto vira uma **textura**; só as **regiões sujas** são enviadas com `glTexSubImage2D`.
- Zoom e pan são feitos na GPU (matriz de transformação), sem reprocessar pixels.
- Filtragem: *nearest* com zoom alto e *linear* com zoom baixo.
- Cursor remoto (pseudo-encoding Cursor) desenhado como sprite sobre a textura.
- Telas maiores que o limite de textura da GPU: dividir em blocos (tiles).
- Renderizar **sob demanda** (`RENDERMODE_WHEN_DIRTY`) para economizar bateria.

---

## 8. Dados e segurança

- **Perfis de conexão**: SharedPreferences (JSON) com nome, host, porta, opções (Room fica para uma versão futura).
- **Senhas**: criptografadas com **Android Keystore** (AES-GCM); nunca em texto puro.
- **Preferências**: DataStore.
- Permissões do app:
  - `INTERNET` (v1)
  - `com.termux.permission.RUN_COMMAND` (v2)
- Aviso na interface quando a conexão **não** for criptografada e o host **não** for localhost.
- Sem telemetria, sem anúncios, sem rastreamento.

---

## 9. Integração com o Termux

### Servidor no Termux (referência)
```
pkg install tigervnc
vncserver -localhost
```
Porta padrão: `5901` (display `:1`).

### Fase v1
Conexão manual em `localhost:5901`, com perfil pré-criado.

### Fase v2: iniciar o servidor pelo app
- Usar a intent `RUN_COMMAND` do Termux.
- Requer no Termux: `allow-external-apps = true` em `~/.termux/termux.properties`.
- Requer declarar `<queries>` para o pacote do Termux no manifesto.
- O app guia o usuário na configuração inicial (tela de ajuda).
- Comandos configuráveis: iniciar, parar, e reiniciar o servidor, com resolução e profundidade de cor.

### Observações
- Recomendar o Termux da **F-Droid/GitHub** (a versão da Play Store está desatualizada).
- O Android pode matar o Termux em segundo plano: orientar a usar `termux-wake-lock`.

---

## 10. Telas do app

1. **Lista de conexões**: cartões com nome/host, botão "+" e atalho Termux.
2. **Editar conexão**: nome, host, porta, senha, qualidade, modo de ponteiro padrão.
3. **Sessão remota**: tela VNC em tela cheia, barra flutuante recolhível (teclado, teclas especiais, modo ponteiro, zoom, desconectar).
4. **Configurações**: tema, comportamento de gestos, tela ligada, reconexão.
5. **Ajuda Termux**: passo a passo para instalar e configurar o servidor.
6. **Sobre/licenças**.

---

## 11. Estrutura do projeto

```
tvnc/
├── app/                      # Módulo Android (Kotlin)
│   └── src/main/
│       ├── java/.../ui/      # Telas Compose
│       ├── java/.../session/ # ViewModel, gestos, fila de entrada
│       ├── java/.../data/    # Room, Keystore, DataStore
│       ├── java/.../render/  # GLSurfaceView + Renderer
│       ├── java/.../jni/     # Declarações native
│       ├── cpp/              # Ponte JNI + CMakeLists
│       └── AndroidManifest.xml
├── core/                     # Núcleo C++ puro (librfb)
│   ├── include/rfb/
│   ├── src/                  # conexão, handshake, auth, decoders, framebuffer
│   ├── third_party/          # zlib, (libjpeg-turbo), (mbedTLS)
│   └── tests/                # GoogleTest + servidor falso
├── tools/                    # Scripts (build no Termux, testes)
└── docs/                     # Este documento e notas
```

### API da ponte JNI (rascunho)
```
nativeCreate(): Long
nativeConnect(handle, host, port, password): Unit
nativeDisconnect(handle): Unit
nativeGetFramebuffer(handle): ByteBuffer
nativeSendPointer(handle, x, y, buttonMask): Unit
nativeSendKey(handle, keysym, down): Unit
nativeSendClipboard(handle, text): Unit        // v2
nativeDestroy(handle): Unit
// Callbacks C++ → Kotlin:
onStateChanged(state, message)
onFrameUpdated(x, y, w, h)
onDesktopResized(w, h)
onServerClipboard(text)                         // v2
onBell()
```

---

## 12. Tratamento de erros

| Situação | Comportamento |
|---|---|
| Servidor offline / recusou | Mensagem clara + botão "Tentar de novo" |
| Senha errada | Voltar à tela de edição com foco no campo senha |
| Tempo esgotado | Timeout de conexão: 10 s; de inatividade: configurável |
| Queda durante a sessão | Manter última imagem, mostrar aviso, reconectar (v2) |
| Encoding/mensagem desconhecida | Registrar e encerrar de forma limpa (sem travar) |
| Resolução remota muito grande | Limitar o uso de memória, avisar o usuário |

Toda leitura de rede valida tamanhos antes de alocar memória (proteção contra dados malformados).

---

## 13. Metas de desempenho

- Conexão em localhost: **abaixo de 1 s**.
- Resolução alvo: 1920×1080 a **~30 fps** em aparelho intermediário com ZRLE.
- Latência de toque → ação remota: **abaixo de 50 ms** em localhost.
- Memória: framebuffer + buffers de decodificação dentro de um orçamento razoável (~2× o tamanho do framebuffer).
- Consumo de bateria: sem desenho quando não há atualizações.

---

## 14. Testes

- **Núcleo C++** (testes próprios, rodam no Termux/PC):
  - Decodificadores com amostras binárias conhecidas.
  - Handshake e autenticação contra um **servidor falso**.
  - Entradas malformadas / fuzzing básico.
- **Integração**: contra o **TigerVNC** real no Termux.
- **App**: testes de ViewModel e de conversão de gestos/teclas; teste manual em aparelho real arm64-v8a e em aparelho real armeabi-v7a.

---

## 15. Roadmap

| Marco | Entrega |
|---|---|
| **M0** | Repositório, build (Gradle + CMake) funcionando, "olá" via JNI |
| **M1** | Núcleo: conexão, handshake, autenticação VNC, init (testes no Termux) |
| **M2** | Decodificadores Raw, CopyRect, ZRLE, framebuffer |
| **M3** | Renderização GL com zoom/pan no app |
| **M4** | Entrada: gestos, modos de ponteiro, teclado e barra de teclas |
| **M5** | Perfis salvos, senhas seguras, telas completas → **release v1.0** |
| **M6** | v2: clipboard, Tight, redimensionamento, integração Termux |
| **M7** | v3: TLS, SSH, múltiplas sessões, extras |

---

## 16. Riscos e mitigação

| Risco | Mitigação |
|---|---|
| ZRLE/Tight complexos | Começar por Raw/CopyRect e testar cada encoding isoladamente |
| Mapeamento de teclado incompleto | Tabela própria + testes; cobrir IME separadamente |
| Android matando processo em segundo plano | Foreground service com notificação (opcional) |
| Textura maior que o limite da GPU | v1: o app avisa e sugere reduzir a resolução do servidor; divisão em tiles fica para a v2 |
| Segurança (dados malformados) | Validação rígida de tamanhos, limites e fuzzing |
| Variações entre servidores VNC | Testar com TigerVNC, x11vnc e (se possível) RealVNC |
| armeabi-v7a (32 bits): menos memória endereçável e desempenho menor | Limitar tamanho do framebuffer nesse ABI, usar NEON e medir em aparelho real |

---

## 17. Licenças e distribuição

- Código próprio: **Apache-2.0** (inclui concessão de patentes e é compatível com todas as dependências previstas).
- Dependências previstas: zlib (zlib license), libjpeg-turbo (BSD/IJG), mbedTLS (Apache-2.0).
- **Não** usar código GPL (ex.: libvncclient) para manter a licença livre.
- Distribuição inicial: APK assinado, via GitHub Releases. F-Droid avaliado depois.

---

## 18. Decisões tomadas

| Item | Decisão |
|---|---|
| Nome | **TVNC** |
| Idioma da interface | **Somente português** |
| ABIs | **arm64-v8a** e **armeabi-v7a** |
| Licença | **Apache-2.0** |
| Interface | **Jetpack Compose** (telas) + `GLSurfaceView` (tela remota) |
| Renderização | **OpenGL ES 2.0**, com zoom/pan na GPU e envio só de regiões sujas |
| minSdk / targetSdk | **26** (Android 8.0) / **34** |
| Perfis salvos | SharedPreferences (JSON) + senha com Android Keystore |
| Testes do núcleo | Programa próprio com servidor VNC falso (`core/run_tests.sh`) |
| Núcleo | **C++17** puro (`librfb`), testável no Termux |
| Ordem das fases | **v1 → v2 → v3**; atalho do Termux fica na v2 |
| Distribuição inicial | APK assinado via GitHub Releases |
