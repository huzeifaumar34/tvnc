// Núcleo RFB/VNC do TVNC. C++17 puro + POSIX + zlib. Não depende do Android.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rfb {

enum class State : int {
  Disconnected = 0,
  Connecting = 1,
  Handshake = 2,
  Authenticating = 3,
  Initializing = 4,
  Active = 5,
  Error = 6,
};

enum class ErrorCode : int { None = 0, Network = 1, Timeout = 2, Auth = 3, Protocol = 4 };

struct CursorImage {
  int width = 0;   // 0 = cursor oculto
  int height = 0;
  int hotX = 0;
  int hotY = 0;
  std::vector<uint8_t> rgba;  // width * height * 4
};

// Faixa de linhas do framebuffer alteradas desde a última leitura.
struct DirtyInfo {
  int y0 = 0;
  int y1 = 0;  // exclusivo; vazio se y1 <= y0
  bool full = false;
};

// Os callbacks são chamados a partir da thread de rede.
struct Callbacks {
  std::function<void(State, ErrorCode, const std::string&)> onState;
  std::function<void()> onFrameUpdated;
  std::function<void(int, int)> onResize;
  std::function<void(const CursorImage&)> onCursor;
  std::function<void(const std::string&)> onClipboard;
  std::function<void()> onBell;
  std::function<void()> onThreadExit;  // último evento antes da thread terminar
};

class Client {
 public:
  explicit Client(Callbacks callbacks);
  ~Client();
  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;

  // Inicia a conexão em uma thread própria (retorna imediatamente).
  void start(const std::string& host, int port, const std::string& password);
  // Encerra e aguarda a thread. Não chamar de dentro de um callback.
  void stop();

  State state() const;

  // Eventos de entrada (ignorados se a sessão não estiver ativa).
  void sendPointer(int x, int y, int buttonMask);
  void sendKey(uint32_t keysym, bool down);

  // Acesso ao framebuffer (RGBA, 4 bytes por pixel) com o mutex travado.
  // Reinicia a informação de "sujo" após chamar `fn`. Retorna false se não há framebuffer.
  bool withFrame(const std::function<void(const uint8_t*, int, int, const DirtyInfo&)>& fn);
  // Marca o framebuffer inteiro como sujo (ex.: contexto OpenGL recriado).
  void invalidateFrame();

 private:
  struct Impl;
  std::unique_ptr<Impl> d_;
};

}  // namespace rfb
