// Implementação do cliente RFB (protocolo VNC) 3.3 / 3.7 / 3.8.
// Encodings: Raw, CopyRect, ZRLE + pseudo: Cursor, DesktopSize, LastRect.
#include "rfb/client.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <zlib.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <thread>

#include "des.h"

namespace rfb {
namespace {

constexpr int kConnectTimeoutMs = 10000;
constexpr int kHandshakeTimeoutMs = 10000;
constexpr int kReadTimeoutMs = 30000;
constexpr int kMaxDim = 16384;
constexpr int64_t kMaxFbBytes = 192LL * 1024 * 1024;
constexpr uint32_t kMaxZrleBytes = 64u * 1024 * 1024;
constexpr size_t kMaxCutTextBytes = 1u * 1024 * 1024;

constexpr int32_t kEncRaw = 0;
constexpr int32_t kEncCopyRect = 1;
constexpr int32_t kEncZrle = 16;
constexpr int32_t kEncCursor = -239;
constexpr int32_t kEncDesktopSize = -223;
constexpr int32_t kEncLastRect = -224;

struct Stopped {};
struct Fail {
  ErrorCode code;
  std::string msg;
};

int64_t nowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }
uint32_t be32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}
void put16(std::vector<uint8_t>& v, uint16_t x) {
  v.push_back(static_cast<uint8_t>(x >> 8));
  v.push_back(static_cast<uint8_t>(x));
}
void put32(std::vector<uint8_t>& v, uint32_t x) {
  for (int s = 24; s >= 0; s -= 8) v.push_back(static_cast<uint8_t>(x >> s));
}

std::string errText(int err) {
  switch (err) {
    case ECONNREFUSED: return "conexão recusada (o servidor VNC está em execução?)";
    case ETIMEDOUT: return "tempo esgotado";
    case ENETUNREACH: return "rede inacessível";
    case EHOSTUNREACH: return "host inacessível";
    default: return std::strerror(err);
  }
}

}  // namespace

struct Client::Impl {
  Callbacks cb;
  std::thread th;
  std::atomic<bool> stopFlag{false};
  std::atomic<int> st{0};

  std::mutex fdMu;
  int fd = -1;
  std::mutex sendMu;

  std::mutex fbMu;
  std::vector<uint8_t> fb;
  int fbW = 0, fbH = 0;
  int dirtyY0 = 0, dirtyY1 = 0;
  bool dirtyFull = false;

  z_stream zs;
  bool zInit = false;

  std::string host, password;
  int port = 0;
  int protoMinor = 8;
  bool errored = false;

  // ---------- estado ----------
  void setState(State s, ErrorCode e = ErrorCode::None, const std::string& msg = std::string()) {
    st.store(static_cast<int>(s));
    if (cb.onState) cb.onState(s, e, msg);
  }

  // ---------- E/S ----------
  void closeSocket() {
    std::lock_guard<std::mutex> a(sendMu);
    std::lock_guard<std::mutex> b(fdMu);
    if (fd >= 0) {
      ::close(fd);
      fd = -1;
    }
  }

  void readExact(void* buf, size_t n, int timeoutMs) {
    uint8_t* p = static_cast<uint8_t*>(buf);
    size_t got = 0;
    const int64_t start = nowMs();
    while (got < n) {
      if (stopFlag.load()) throw Stopped{};
      int slice = 500;
      if (timeoutMs >= 0) {
        int64_t remaining = timeoutMs - (nowMs() - start);
        if (remaining <= 0) throw Fail{ErrorCode::Timeout, "Tempo esgotado aguardando o servidor"};
        slice = static_cast<int>(std::min<int64_t>(slice, remaining));
      }
      pollfd pfd{fd, POLLIN, 0};
      int r = ::poll(&pfd, 1, slice);
      if (r < 0) {
        if (errno == EINTR) continue;
        if (stopFlag.load()) throw Stopped{};
        throw Fail{ErrorCode::Network, "Erro de rede: " + errText(errno)};
      }
      if (r == 0) continue;
      ssize_t k = ::recv(fd, p + got, n - got, 0);
      if (k == 0) {
        if (stopFlag.load()) throw Stopped{};
        throw Fail{ErrorCode::Network, "Conexão encerrada pelo servidor"};
      }
      if (k < 0) {
        if (errno == EINTR || errno == EAGAIN) continue;
        if (stopFlag.load()) throw Stopped{};
        throw Fail{ErrorCode::Network, "Erro de rede: " + errText(errno)};
      }
      got += static_cast<size_t>(k);
    }
  }

  uint8_t read8(int to = kReadTimeoutMs) {
    uint8_t v;
    readExact(&v, 1, to);
    return v;
  }
  uint16_t read16(int to = kReadTimeoutMs) {
    uint8_t b[2];
    readExact(b, 2, to);
    return be16(b);
  }
  uint32_t read32(int to = kReadTimeoutMs) {
    uint8_t b[4];
    readExact(b, 4, to);
    return be32(b);
  }

  bool sendBytes(const void* data, size_t n) {
    std::lock_guard<std::mutex> lk(sendMu);
    if (fd < 0) return false;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    size_t sent = 0;
    while (sent < n) {
      ssize_t k = ::send(fd, p + sent, n - sent, MSG_NOSIGNAL);
      if (k < 0) {
        if (errno == EINTR) continue;
        return false;
      }
      sent += static_cast<size_t>(k);
    }
    return true;
  }

  void sendOrThrow(const void* data, size_t n) {
    if (!sendBytes(data, n)) {
      if (stopFlag.load()) throw Stopped{};
      throw Fail{ErrorCode::Network, "Falha ao enviar dados ao servidor"};
    }
  }

  // ---------- conexão ----------
  void connectSocket() {
    addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    const std::string portStr = std::to_string(port);
    if (::getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res) != 0 || !res) {
      throw Fail{ErrorCode::Network, "Não foi possível resolver o endereço \"" + host + "\""};
    }
    struct Guard {
      addrinfo* r;
      ~Guard() { ::freeaddrinfo(r); }
    } guard{res};

    std::string lastErr = "erro desconhecido";
    bool timedOut = false;
    for (addrinfo* ai = res; ai; ai = ai->ai_next) {
      if (stopFlag.load()) throw Stopped{};
      int s = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
      if (s < 0) continue;
      int flags = ::fcntl(s, F_GETFL, 0);
      ::fcntl(s, F_SETFL, flags | O_NONBLOCK);
      int r = ::connect(s, ai->ai_addr, ai->ai_addrlen);
      if (r < 0 && errno != EINPROGRESS) {
        lastErr = errText(errno);
        ::close(s);
        continue;
      }
      if (r < 0) {
        bool ok = false;
        const int64_t start = nowMs();
        while (true) {
          if (stopFlag.load()) {
            ::close(s);
            throw Stopped{};
          }
          int64_t el = nowMs() - start;
          if (el >= kConnectTimeoutMs) {
            timedOut = true;
            break;
          }
          pollfd p{s, POLLOUT, 0};
          int pr = ::poll(&p, 1, static_cast<int>(std::min<int64_t>(200, kConnectTimeoutMs - el)));
          if (pr < 0 && errno == EINTR) continue;
          if (pr < 0) break;
          if (pr > 0) {
            int err = 0;
            socklen_t len = sizeof(err);
            ::getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len);
            if (err == 0) ok = true;
            else lastErr = errText(err);
            break;
          }
        }
        if (!ok) {
          ::close(s);
          continue;
        }
      }
      ::fcntl(s, F_SETFL, flags);  // volta ao modo bloqueante
      int one = 1;
      ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
      ::setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
      timeval tv{10, 0};
      ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
      {
        std::lock_guard<std::mutex> lk(fdMu);
        fd = s;
      }
      return;
    }
    if (timedOut) throw Fail{ErrorCode::Timeout, "Tempo esgotado ao conectar a " + host + ":" + portStr};
    throw Fail{ErrorCode::Network, "Não foi possível conectar a " + host + ":" + portStr + " (" + lastErr + ")"};
  }

  std::string readReason() {
    uint32_t len = read32(kHandshakeTimeoutMs);
    if (len > 4096) return std::string();
    std::string s(len, '\0');
    if (len) readExact(&s[0], len, kHandshakeTimeoutMs);
    return s;
  }

  void handshake() {
    char ver[13];
    std::memset(ver, 0, sizeof(ver));
    readExact(ver, 12, kHandshakeTimeoutMs);
    int major = 0, minor = 0;
    if (std::memcmp(ver, "RFB ", 4) != 0 || ver[11] != '\n' ||
        std::sscanf(ver + 4, "%3d.%3d", &major, &minor) != 2 || major != 3) {
      throw Fail{ErrorCode::Protocol, "O servidor não parece ser um servidor VNC (RFB)"};
    }
    protoMinor = minor >= 8 ? 8 : (minor == 7 ? 7 : 3);
    const char* reply = protoMinor == 8 ? "RFB 003.008\n" : (protoMinor == 7 ? "RFB 003.007\n" : "RFB 003.003\n");
    sendOrThrow(reply, 12);

    uint8_t secType = 0;
    if (protoMinor >= 7) {
      uint8_t n = read8(kHandshakeTimeoutMs);
      if (n == 0) {
        std::string why = readReason();
        throw Fail{ErrorCode::Protocol, "Servidor recusou a conexão" + (why.empty() ? std::string() : ": " + why)};
      }
      std::vector<uint8_t> types(n);
      readExact(types.data(), n, kHandshakeTimeoutMs);
      bool hasNone = false, hasVnc = false;
      for (uint8_t t : types) {
        if (t == 1) hasNone = true;
        if (t == 2) hasVnc = true;
      }
      if (hasVnc && !password.empty()) secType = 2;
      else if (hasNone) secType = 1;
      else if (hasVnc) throw Fail{ErrorCode::Auth, "O servidor exige senha"};
      else throw Fail{ErrorCode::Protocol, "O servidor não oferece um tipo de segurança suportado"};
      sendOrThrow(&secType, 1);
    } else {
      uint32_t t = read32(kHandshakeTimeoutMs);
      if (t == 0) {
        std::string why = readReason();
        throw Fail{ErrorCode::Protocol, "Servidor recusou a conexão" + (why.empty() ? std::string() : ": " + why)};
      }
      if (t == 1) secType = 1;
      else if (t == 2) {
        if (password.empty()) throw Fail{ErrorCode::Auth, "O servidor exige senha"};
        secType = 2;
      } else throw Fail{ErrorCode::Protocol, "O servidor não oferece um tipo de segurança suportado"};
    }

    setState(State::Authenticating);
    if (secType == 2) {
      uint8_t challenge[16], resp[16];
      readExact(challenge, 16, kHandshakeTimeoutMs);
      vncAuthResponse(challenge, password, resp);
      sendOrThrow(resp, 16);
    }
    if (protoMinor >= 8 || secType == 2) {
      uint32_t r = read32(kHandshakeTimeoutMs);
      if (r != 0) {
        if (protoMinor >= 8) readReason();  // texto do servidor costuma vir em inglês; ignorado
        if (r == 2) throw Fail{ErrorCode::Auth, "Muitas tentativas de autenticação. Aguarde e tente de novo"};
        throw Fail{ErrorCode::Auth, "Senha incorreta"};
      }
    }
  }

  // ---------- framebuffer ----------
  void allocFb(int w, int h) {
    if (w <= 0 || h <= 0 || w > kMaxDim || h > kMaxDim ||
        static_cast<int64_t>(w) * h * 4 > kMaxFbBytes) {
      throw Fail{ErrorCode::Protocol, "Tamanho de tela remota não suportado (" + std::to_string(w) + "x" + std::to_string(h) + ")"};
    }
    std::lock_guard<std::mutex> lk(fbMu);
    fb.assign(static_cast<size_t>(w) * h * 4, 0);
    for (size_t i = 3; i < fb.size(); i += 4) fb[i] = 255;
    fbW = w;
    fbH = h;
    dirtyFull = true;
    dirtyY0 = 0;
    dirtyY1 = h;
  }

  void markDirty(int y0, int y1) {  // chamar com fbMu travado
    if (dirtyY1 <= dirtyY0) {
      dirtyY0 = y0;
      dirtyY1 = y1;
    } else {
      dirtyY0 = std::min(dirtyY0, y0);
      dirtyY1 = std::max(dirtyY1, y1);
    }
  }

  void checkRect(int x, int y, int w, int h) const {
    if (x < 0 || y < 0 || w < 0 || h < 0 || x + w > fbW || y + h > fbH) {
      throw Fail{ErrorCode::Protocol, "O servidor enviou uma região fora da tela"};
    }
  }

  // ---------- mensagens cliente -> servidor ----------
  void sendSetup() {
    uint8_t pf[20];
    std::memset(pf, 0, sizeof(pf));
    pf[0] = 0;                 // SetPixelFormat
    pf[4] = 32;                // bits por pixel
    pf[5] = 24;                // profundidade
    pf[6] = 0;                 // little-endian
    pf[7] = 1;                 // true colour
    pf[9] = 255; pf[11] = 255; pf[13] = 255;  // máximos R, G, B
    pf[14] = 0; pf[15] = 8; pf[16] = 16;      // deslocamentos R, G, B -> bytes R,G,B,X
    sendOrThrow(pf, sizeof(pf));

    const int32_t encs[] = {kEncZrle, kEncCopyRect, kEncRaw, kEncCursor, kEncDesktopSize, kEncLastRect};
    std::vector<uint8_t> m;
    m.push_back(2);
    m.push_back(0);
    put16(m, static_cast<uint16_t>(sizeof(encs) / sizeof(encs[0])));
    for (int32_t e : encs) put32(m, static_cast<uint32_t>(e));
    sendOrThrow(m.data(), m.size());
  }

  void sendUpdateRequest(bool incremental) {
    uint8_t m[10] = {3, static_cast<uint8_t>(incremental ? 1 : 0), 0, 0, 0, 0,
                     static_cast<uint8_t>(fbW >> 8), static_cast<uint8_t>(fbW),
                     static_cast<uint8_t>(fbH >> 8), static_cast<uint8_t>(fbH)};
    sendOrThrow(m, sizeof(m));
  }

  void initialize() {
    uint8_t one = 1;  // ClientInit: compartilhar
    sendOrThrow(&one, 1);
    uint8_t hdr[24];
    readExact(hdr, sizeof(hdr), kHandshakeTimeoutMs);
    int w = be16(hdr), h = be16(hdr + 2);
    uint32_t nameLen = be32(hdr + 20);
    if (nameLen > 4096) throw Fail{ErrorCode::Protocol, "Nome da área de trabalho inválido"};
    std::string name(nameLen, '\0');
    if (nameLen) readExact(&name[0], nameLen, kHandshakeTimeoutMs);
    allocFb(w, h);
    if (cb.onResize) cb.onResize(w, h);
    sendSetup();
    sendUpdateRequest(false);
  }

  // ---------- decodificadores ----------
  void decodeRaw(int x, int y, int w, int h) {
    checkRect(x, y, w, h);
    const size_t rowBytes = static_cast<size_t>(w) * 4;
    std::vector<uint8_t> buf(rowBytes * h);
    if (!buf.empty()) readExact(buf.data(), buf.size(), kReadTimeoutMs);
    std::lock_guard<std::mutex> lk(fbMu);
    for (int r = 0; r < h; r++) {
      std::memcpy(&fb[(static_cast<size_t>(y + r) * fbW + x) * 4], &buf[r * rowBytes], rowBytes);
    }
    if (h > 0) markDirty(y, y + h);
  }

  void decodeCopyRect(int x, int y, int w, int h) {
    uint8_t s[4];
    readExact(s, 4, kReadTimeoutMs);
    int sx = be16(s), sy = be16(s + 2);
    checkRect(x, y, w, h);
    checkRect(sx, sy, w, h);
    if (w == 0 || h == 0) return;
    std::lock_guard<std::mutex> lk(fbMu);
    const size_t rowBytes = static_cast<size_t>(w) * 4;
    if (sy < y) {
      for (int r = h - 1; r >= 0; r--)
        std::memmove(&fb[(static_cast<size_t>(y + r) * fbW + x) * 4], &fb[(static_cast<size_t>(sy + r) * fbW + sx) * 4], rowBytes);
    } else {
      for (int r = 0; r < h; r++)
        std::memmove(&fb[(static_cast<size_t>(y + r) * fbW + x) * 4], &fb[(static_cast<size_t>(sy + r) * fbW + sx) * 4], rowBytes);
    }
    markDirty(y, y + h);
  }

  void inflateRect(const std::vector<uint8_t>& comp, size_t limit, std::vector<uint8_t>& out) {
    zs.next_in = const_cast<uint8_t*>(comp.data());
    zs.avail_in = static_cast<uInt>(comp.size());
    constexpr size_t kChunk = 65536;
    while (true) {
      size_t old = out.size();
      out.resize(old + kChunk);
      zs.next_out = out.data() + old;
      zs.avail_out = static_cast<uInt>(kChunk);
      int r = ::inflate(&zs, Z_SYNC_FLUSH);
      out.resize(old + kChunk - zs.avail_out);
      if (r != Z_OK && r != Z_BUF_ERROR && r != Z_STREAM_END) {
        throw Fail{ErrorCode::Protocol, "Erro ao descompactar dados ZRLE"};
      }
      if (out.size() > limit) throw Fail{ErrorCode::Protocol, "Dados ZRLE maiores que o esperado"};
      if (r == Z_STREAM_END) break;
      if (zs.avail_in == 0 && zs.avail_out != 0) break;
    }
  }

  void decodeZrle(int x, int y, int w, int h) {
    checkRect(x, y, w, h);
    uint32_t len = read32(kReadTimeoutMs);
    if (len > kMaxZrleBytes) throw Fail{ErrorCode::Protocol, "Bloco ZRLE grande demais"};
    std::vector<uint8_t> comp(len);
    if (len) readExact(comp.data(), len, kReadTimeoutMs);

    const size_t tiles = static_cast<size_t>((w + 63) / 64) * static_cast<size_t>((h + 63) / 64);
    const size_t limit = static_cast<size_t>(w) * h * 4 + tiles * 16 + 4096;
    std::vector<uint8_t> out;
    out.reserve(std::min<size_t>(limit, 1u << 20));
    inflateRect(comp, limit, out);
    if (w == 0 || h == 0) return;

    const uint8_t* p = out.data();
    const uint8_t* end = p + out.size();
    auto need = [&](size_t n) {
      if (static_cast<size_t>(end - p) < n) throw Fail{ErrorCode::Protocol, "Dados ZRLE truncados"};
    };
    auto readRun = [&]() -> size_t {
      size_t run = 1;
      uint8_t b;
      do {
        need(1);
        b = *p++;
        run += b;
      } while (b == 255);
      return run;
    };

    std::lock_guard<std::mutex> lk(fbMu);
    if (x + w > fbW || y + h > fbH) throw Fail{ErrorCode::Protocol, "O servidor enviou uma região fora da tela"};

    for (int ty = y; ty < y + h; ty += 64) {
      const int th = std::min(64, y + h - ty);
      for (int tx = x; tx < x + w; tx += 64) {
        const int tw = std::min(64, x + w - tx);
        const size_t npix = static_cast<size_t>(tw) * th;
        auto put = [&](size_t n, const uint8_t* c) {
          int px = tx + static_cast<int>(n % tw);
          int py = ty + static_cast<int>(n / tw);
          uint8_t* d = &fb[(static_cast<size_t>(py) * fbW + px) * 4];
          d[0] = c[0]; d[1] = c[1]; d[2] = c[2]; d[3] = 255;
        };

        need(1);
        const uint8_t sub = *p++;
        const bool rle = (sub & 0x80) != 0;
        const int ps = sub & 0x7F;

        if (!rle) {
          if (ps == 0) {  // CPIXELs crus
            need(npix * 3);
            for (size_t i = 0; i < npix; i++) put(i, p + i * 3);
            p += npix * 3;
          } else if (ps == 1) {  // cor sólida
            need(3);
            const uint8_t* c = p;
            p += 3;
            for (size_t i = 0; i < npix; i++) put(i, c);
          } else if (ps <= 16) {  // paleta empacotada
            need(static_cast<size_t>(ps) * 3);
            const uint8_t* pal = p;
            p += ps * 3;
            const int bpp = ps == 2 ? 1 : (ps <= 4 ? 2 : 4);
            const size_t rowBytes = (static_cast<size_t>(tw) * bpp + 7) / 8;
            need(rowBytes * th);
            for (int r = 0; r < th; r++) {
              const uint8_t* row = p + rowBytes * r;
              for (int c = 0; c < tw; c++) {
                int bitpos = c * bpp;
                int shift = 8 - bpp - (bitpos & 7);
                int idx = (row[bitpos >> 3] >> shift) & ((1 << bpp) - 1);
                if (idx >= ps) throw Fail{ErrorCode::Protocol, "Índice de paleta ZRLE inválido"};
                put(static_cast<size_t>(r) * tw + c, pal + idx * 3);
              }
            }
            p += rowBytes * th;
          } else {
            throw Fail{ErrorCode::Protocol, "Subcodificação ZRLE inválida"};
          }
        } else {
          size_t n = 0;
          if (ps == 0) {  // RLE simples
            while (n < npix) {
              need(3);
              const uint8_t* c = p;
              p += 3;
              size_t run = readRun();
              if (n + run > npix) throw Fail{ErrorCode::Protocol, "Corrida ZRLE excede o bloco"};
              for (size_t k = 0; k < run; k++) put(n + k, c);
              n += run;
            }
          } else if (ps >= 2) {  // RLE com paleta
            need(static_cast<size_t>(ps) * 3);
            const uint8_t* pal = p;
            p += ps * 3;
            while (n < npix) {
              need(1);
              uint8_t i = *p++;
              size_t run = 1;
              if (i & 0x80) {
                run = readRun();
                i &= 0x7F;
              }
              if (i >= ps) throw Fail{ErrorCode::Protocol, "Índice de paleta ZRLE inválido"};
              if (n + run > npix) throw Fail{ErrorCode::Protocol, "Corrida ZRLE excede o bloco"};
              for (size_t k = 0; k < run; k++) put(n + k, pal + i * 3);
              n += run;
            }
          } else {
            throw Fail{ErrorCode::Protocol, "Subcodificação ZRLE inválida"};
          }
        }
      }
    }
    markDirty(y, y + h);
  }

  void decodeCursor(int hotX, int hotY, int w, int h) {
    if (w > 1024 || h > 1024) throw Fail{ErrorCode::Protocol, "Cursor grande demais"};
    CursorImage img;
    img.width = w;
    img.height = h;
    img.hotX = hotX;
    img.hotY = hotY;
    if (w > 0 && h > 0) {
      std::vector<uint8_t> pix(static_cast<size_t>(w) * h * 4);
      const size_t maskRow = (static_cast<size_t>(w) + 7) / 8;
      std::vector<uint8_t> mask(maskRow * h);
      readExact(pix.data(), pix.size(), kReadTimeoutMs);
      readExact(mask.data(), mask.size(), kReadTimeoutMs);
      img.rgba.resize(pix.size());
      for (int r = 0; r < h; r++) {
        for (int c = 0; c < w; c++) {
          size_t i = (static_cast<size_t>(r) * w + c) * 4;
          bool on = (mask[r * maskRow + (c >> 3)] >> (7 - (c & 7))) & 1;
          img.rgba[i] = pix[i];
          img.rgba[i + 1] = pix[i + 1];
          img.rgba[i + 2] = pix[i + 2];
          img.rgba[i + 3] = on ? 255 : 0;
        }
      }
    } else {
      img.width = img.height = 0;
    }
    if (cb.onCursor) cb.onCursor(img);
  }

  void decodeDesktopSize(int w, int h) {
    allocFb(w, h);
    if (cb.onResize) cb.onResize(w, h);
  }

  // ---------- mensagens servidor -> cliente ----------
  void handleUpdate() {
    read8();  // padding
    const int n = read16();
    for (int i = 0; i < n; i++) {
      uint8_t h[12];
      readExact(h, sizeof(h), kReadTimeoutMs);
      const int x = be16(h), y = be16(h + 2), w = be16(h + 4), hh = be16(h + 6);
      const int32_t enc = static_cast<int32_t>(be32(h + 8));
      if (enc == kEncLastRect) break;
      switch (enc) {
        case kEncRaw: decodeRaw(x, y, w, hh); break;
        case kEncCopyRect: decodeCopyRect(x, y, w, hh); break;
        case kEncZrle: decodeZrle(x, y, w, hh); break;
        case kEncCursor: decodeCursor(x, y, w, hh); break;
        case kEncDesktopSize: decodeDesktopSize(w, hh); break;
        default: throw Fail{ErrorCode::Protocol, "O servidor usou um encoding não suportado (" + std::to_string(enc) + ")"};
      }
    }
    if (cb.onFrameUpdated) cb.onFrameUpdated();
    sendUpdateRequest(true);
  }

  void skipBytes(size_t n) {
    uint8_t buf[4096];
    while (n > 0) {
      size_t k = std::min(n, sizeof(buf));
      readExact(buf, k, kReadTimeoutMs);
      n -= k;
    }
  }

  void mainLoop() {
    while (true) {
      uint8_t type;
      readExact(&type, 1, -1);
      switch (type) {
        case 0: handleUpdate(); break;
        case 1: {  // SetColourMapEntries (ignorado: usamos true colour)
          uint8_t h[5];
          readExact(h, sizeof(h), kReadTimeoutMs);
          skipBytes(static_cast<size_t>(be16(h + 3)) * 6);
          break;
        }
        case 2:
          if (cb.onBell) cb.onBell();
          break;
        case 3: {  // ServerCutText
          uint8_t pad[3];
          readExact(pad, 3, kReadTimeoutMs);
          uint32_t len = read32();
          if (len > kMaxCutTextBytes) {
            skipBytes(len);
          } else {
            std::string s(len, '\0');
            if (len) readExact(&s[0], len, kReadTimeoutMs);
            if (cb.onClipboard) cb.onClipboard(s);
          }
          break;
        }
        default: throw Fail{ErrorCode::Protocol, "Mensagem desconhecida do servidor (" + std::to_string(type) + ")"};
      }
    }
  }

  // ---------- thread ----------
  void resetSession() {
    {
      std::lock_guard<std::mutex> lk(fbMu);
      fb.clear();
      fbW = fbH = 0;
      dirtyY0 = dirtyY1 = 0;
      dirtyFull = false;
    }
    if (zInit) {
      ::inflateEnd(&zs);
      zInit = false;
    }
    std::memset(&zs, 0, sizeof(zs));
    if (::inflateInit(&zs) != Z_OK) throw Fail{ErrorCode::Protocol, "Falha ao iniciar zlib"};
    zInit = true;
    errored = false;
  }

  void run() {
    try {
      resetSession();
      setState(State::Connecting);
      connectSocket();
      setState(State::Handshake);
      handshake();
      setState(State::Initializing);
      initialize();
      setState(State::Active);
      mainLoop();
    } catch (const Stopped&) {
    } catch (const Fail& f) {
      if (!stopFlag.load()) {
        errored = true;
        closeSocket();
        setState(State::Error, f.code, f.msg);
      }
    } catch (const std::bad_alloc&) {
      errored = true;
      closeSocket();
      setState(State::Error, ErrorCode::Protocol, "Memória insuficiente");
    } catch (...) {
      errored = true;
      closeSocket();
      setState(State::Error, ErrorCode::Protocol, "Erro interno inesperado");
    }
    closeSocket();
    if (zInit) {
      ::inflateEnd(&zs);
      zInit = false;
    }
    if (!errored) setState(State::Disconnected);
    if (cb.onThreadExit) cb.onThreadExit();
  }
};

// ---------- API pública ----------
Client::Client(Callbacks callbacks) : d_(new Impl) {
  d_->cb = std::move(callbacks);
  std::memset(&d_->zs, 0, sizeof(d_->zs));
}

Client::~Client() { stop(); }

void Client::start(const std::string& host, int port, const std::string& password) {
  stop();
  d_->stopFlag.store(false);
  d_->host = host;
  d_->port = port;
  d_->password = password;
  d_->th = std::thread([this] { d_->run(); });
}

void Client::stop() {
  d_->stopFlag.store(true);
  {
    std::lock_guard<std::mutex> lk(d_->fdMu);
    if (d_->fd >= 0) ::shutdown(d_->fd, SHUT_RDWR);
  }
  if (d_->th.joinable()) d_->th.join();
}

State Client::state() const { return static_cast<State>(d_->st.load()); }

void Client::sendPointer(int x, int y, int buttonMask) {
  if (state() != State::Active) return;
  x = std::max(0, std::min(65535, x));
  y = std::max(0, std::min(65535, y));
  uint8_t m[6] = {5, static_cast<uint8_t>(buttonMask), static_cast<uint8_t>(x >> 8), static_cast<uint8_t>(x),
                  static_cast<uint8_t>(y >> 8), static_cast<uint8_t>(y)};
  d_->sendBytes(m, sizeof(m));
}

void Client::sendKey(uint32_t keysym, bool down) {
  if (state() != State::Active) return;
  uint8_t m[8] = {4, static_cast<uint8_t>(down ? 1 : 0), 0, 0,
                  static_cast<uint8_t>(keysym >> 24), static_cast<uint8_t>(keysym >> 16),
                  static_cast<uint8_t>(keysym >> 8), static_cast<uint8_t>(keysym)};
  d_->sendBytes(m, sizeof(m));
}

bool Client::withFrame(const std::function<void(const uint8_t*, int, int, const DirtyInfo&)>& fn) {
  std::lock_guard<std::mutex> lk(d_->fbMu);
  if (d_->fb.empty()) return false;
  DirtyInfo di;
  di.y0 = d_->dirtyY0;
  di.y1 = d_->dirtyY1;
  di.full = d_->dirtyFull;
  fn(d_->fb.data(), d_->fbW, d_->fbH, di);
  d_->dirtyY0 = d_->dirtyY1 = 0;
  d_->dirtyFull = false;
  return true;
}

void Client::invalidateFrame() {
  std::lock_guard<std::mutex> lk(d_->fbMu);
  if (d_->fb.empty()) return;
  d_->dirtyFull = true;
  d_->dirtyY0 = 0;
  d_->dirtyY1 = d_->fbH;
}

}  // namespace rfb
