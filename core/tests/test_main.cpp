// Testes do núcleo RFB sem dependências externas (apenas zlib).
// Sobe um servidor VNC falso em localhost e valida handshake, autenticação e decodificadores.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <zlib.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../src/des.h"
#include "rfb/client.h"

static int g_fail = 0, g_checks = 0;
#define CHECK(cond)                                                          \
  do {                                                                       \
    g_checks++;                                                              \
    if (!(cond)) {                                                           \
      g_fail++;                                                              \
      std::printf("  FALHOU: %s (linha %d)\n", #cond, __LINE__);             \
    }                                                                        \
  } while (0)

using Bytes = std::vector<uint8_t>;

// ---------------- servidor falso ----------------
struct FakeServer {
  int listenFd = -1, port = 0, conn = -1;
  std::thread th;
  std::string password;
  std::function<void(FakeServer&)> script;

  FakeServer(std::string pw, std::function<void(FakeServer&)> s) : password(std::move(pw)), script(std::move(s)) {
    listenFd = ::socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    ::setsockopt(listenFd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = 0;
    ::bind(listenFd, reinterpret_cast<sockaddr*>(&a), sizeof(a));
    ::listen(listenFd, 1);
    socklen_t len = sizeof(a);
    ::getsockname(listenFd, reinterpret_cast<sockaddr*>(&a), &len);
    port = ntohs(a.sin_port);
    th = std::thread([this] {
      conn = ::accept(listenFd, nullptr, nullptr);
      if (conn >= 0) script(*this);
      if (conn >= 0) ::close(conn);
    });
  }
  ~FakeServer() {
    if (conn >= 0) ::shutdown(conn, SHUT_RDWR);
    ::shutdown(listenFd, SHUT_RDWR);
    if (th.joinable()) th.join();
    ::close(listenFd);
  }

  bool rd(void* b, size_t n) {
    uint8_t* p = static_cast<uint8_t*>(b);
    size_t g = 0;
    while (g < n) {
      ssize_t k = ::recv(conn, p + g, n - g, 0);
      if (k <= 0) return false;
      g += k;
    }
    return true;
  }
  void wr(const Bytes& v) { wr(v.data(), v.size()); }
  void wr(const void* b, size_t n) {
    const uint8_t* p = static_cast<const uint8_t*>(b);
    size_t s = 0;
    while (s < n) {
      ssize_t k = ::send(conn, p + s, n - s, MSG_NOSIGNAL);
      if (k <= 0) return;
      s += k;
    }
  }
};

static void p16(Bytes& v, int x) { v.push_back((x >> 8) & 255); v.push_back(x & 255); }
static void p32(Bytes& v, uint32_t x) { for (int s = 24; s >= 0; s -= 8) v.push_back((x >> s) & 255); }
static void pStr(Bytes& v, const char* s) { while (*s) v.push_back(*s++); }
static void rectHdr(Bytes& v, int x, int y, int w, int h, int32_t enc) { p16(v, x); p16(v, y); p16(v, w); p16(v, h); p32(v, (uint32_t)enc); }

// Executa o handshake 3.8 com autenticação VNC. Retorna false se a senha não confere.
static bool serverHandshake(FakeServer& s, int w, int h) {
  s.wr("RFB 003.008\n", 12);
  char ver[12];
  if (!s.rd(ver, 12)) return false;
  Bytes sec = {1, 2};
  s.wr(sec);
  uint8_t chosen;
  if (!s.rd(&chosen, 1) || chosen != 2) return false;
  uint8_t ch[16];
  for (int i = 0; i < 16; i++) ch[i] = (uint8_t)(i * 17 + 3);
  s.wr(ch, 16);
  uint8_t resp[16], expect[16];
  if (!s.rd(resp, 16)) return false;
  rfb::vncAuthResponse(ch, s.password, expect);
  if (std::memcmp(resp, expect, 16) != 0) {
    Bytes bad;
    p32(bad, 1);
    p32(bad, 5);
    pStr(bad, "falha");
    s.wr(bad);
    return false;
  }
  Bytes ok;
  p32(ok, 0);
  s.wr(ok);
  uint8_t shared;
  s.rd(&shared, 1);
  Bytes init;
  p16(init, w); p16(init, h);
  uint8_t pf[16] = {32, 24, 0, 1, 0, 255, 0, 255, 0, 255, 0, 8, 16, 0, 0, 0};
  init.insert(init.end(), pf, pf + 16);
  p32(init, 5);
  pStr(init, "teste");
  s.wr(init);
  // SetPixelFormat (20), SetEncodings, FramebufferUpdateRequest (10)
  uint8_t spf[20];
  if (!s.rd(spf, 20)) return false;
  uint8_t se[4];
  if (!s.rd(se, 4)) return false;
  int n = (se[2] << 8) | se[3];
  Bytes encs(n * 4);
  if (!s.rd(encs.data(), encs.size())) return false;
  uint8_t req[10];
  return s.rd(req, 10);
}

static bool serverWaitRequest(FakeServer& s) {
  uint8_t req[10];
  return s.rd(req, 10);
}

// ---------------- observador do cliente ----------------
struct Obs {
  std::mutex mu;
  std::condition_variable cv;
  int frames = 0, resizes = 0, cursors = 0, bells = 0;
  int rw = 0, rh = 0;
  rfb::State state = rfb::State::Disconnected;
  rfb::ErrorCode err = rfb::ErrorCode::None;
  std::string msg;
  rfb::CursorImage cursor;
  std::atomic<bool> exited{false};

  rfb::Callbacks callbacks() {
    rfb::Callbacks c;
    c.onState = [this](rfb::State s, rfb::ErrorCode e, const std::string& m) {
      std::lock_guard<std::mutex> l(mu);
      state = s; err = e; msg = m;
      cv.notify_all();
    };
    c.onFrameUpdated = [this] { std::lock_guard<std::mutex> l(mu); frames++; cv.notify_all(); };
    c.onResize = [this](int w, int h) { std::lock_guard<std::mutex> l(mu); resizes++; rw = w; rh = h; cv.notify_all(); };
    c.onCursor = [this](const rfb::CursorImage& i) { std::lock_guard<std::mutex> l(mu); cursors++; cursor = i; cv.notify_all(); };
    c.onBell = [this] { std::lock_guard<std::mutex> l(mu); bells++; cv.notify_all(); };
    c.onThreadExit = [this] { exited = true; };
    return c;
  }
  bool waitFor(const std::function<bool()>& pred, int ms = 4000) {
    std::unique_lock<std::mutex> l(mu);
    return cv.wait_for(l, std::chrono::milliseconds(ms), pred);
  }
};

struct Px { int r, g, b; };
static Px pixelAt(rfb::Client& c, int x, int y) {
  Px out{-1, -1, -1};
  c.withFrame([&](const uint8_t* d, int w, int h, const rfb::DirtyInfo&) {
    if (x < w && y < h) { const uint8_t* p = d + ((size_t)y * w + x) * 4; out = {p[0], p[1], p[2]}; }
  });
  return out;
}
static bool is(Px p, int r, int g, int b) { return p.r == r && p.g == g && p.b == b; }

// Compressor ZRLE do servidor falso (fluxo zlib contínuo entre retângulos).
struct ZEnc {
  z_stream z;
  ZEnc() { std::memset(&z, 0, sizeof(z)); deflateInit(&z, Z_DEFAULT_COMPRESSION); }
  ~ZEnc() { deflateEnd(&z); }
  Bytes pack(const Bytes& in) {
    Bytes out(in.size() + 1024);
    z.next_in = const_cast<uint8_t*>(in.data());
    z.avail_in = in.size();
    z.next_out = out.data();
    z.avail_out = out.size();
    deflate(&z, Z_SYNC_FLUSH);
    out.resize(out.size() - z.avail_out);
    return out;
  }
};

// ---------------- testes ----------------
static void testDes() {
  std::printf("[des]\n");
  const uint8_t key[8] = {0x13, 0x34, 0x57, 0x79, 0x9B, 0xBC, 0xDF, 0xF1};
  const uint8_t in[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
  const uint8_t exp[8] = {0x85, 0xE8, 0x13, 0x54, 0x0F, 0x0A, 0xB4, 0x05};
  uint8_t out[8];
  rfb::desEncryptBlock(key, in, out);
  CHECK(std::memcmp(out, exp, 8) == 0);
  // segundo vetor clássico: chave 0000..., texto 0000... -> 8CA64DE9C1B123A7
  const uint8_t z[8] = {0};
  const uint8_t exp2[8] = {0x8C, 0xA6, 0x4D, 0xE9, 0xC1, 0xB1, 0x23, 0xA7};
  rfb::desEncryptBlock(z, z, out);
  CHECK(std::memcmp(out, exp2, 8) == 0);
}

static void testSession() {
  std::printf("[sessão completa: auth + Raw + CopyRect + Cursor + ZRLE + DesktopSize]\n");
  ZEnc zenc;
  // O servidor só envia cada atualização depois que o teste terminou de conferir a anterior
  // (evita corrida: a atualização seguinte sobrescreve ou redimensiona o framebuffer).
  std::atomic<int> gate{0};
  auto waitGate = [&](int n) {
    for (int i = 0; i < 1000 && gate.load() < n; i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  };
  FakeServer srv("segredo", [&](FakeServer& s) {
    if (!serverHandshake(s, 130, 70)) return;

    // Atualização 1: Raw 2x2 em (0,0), CopyRect (0,0)->(10,10) 2x2, cursor 2x2, Bell
    Bytes u;
    u.push_back(0); u.push_back(0); p16(u, 3);
    rectHdr(u, 0, 0, 2, 2, 0);
    const uint8_t raw[16] = {255, 0, 0, 0, 0, 255, 0, 0, 0, 0, 255, 0, 10, 20, 30, 0};
    u.insert(u.end(), raw, raw + 16);
    rectHdr(u, 10, 10, 2, 2, 1);
    p16(u, 0); p16(u, 0);
    rectHdr(u, 1, 1, 2, 2, -239);
    const uint8_t cp[16] = {1, 2, 3, 0, 4, 5, 6, 0, 7, 8, 9, 0, 11, 12, 13, 0};
    u.insert(u.end(), cp, cp + 16);
    u.push_back(0x80); u.push_back(0x40);
    s.wr(u);
    Bytes bell = {2};
    s.wr(bell);
    if (!serverWaitRequest(s)) return;

    // Atualização 2: ZRLE tela inteira (130x70 = 3x2 tiles)
    waitGate(1);
    Bytes z;
    // (0,0) 64x64 sólido
    z.push_back(1); z.push_back(255); z.push_back(0); z.push_back(0);
    // (1,0) 64x64 cru: (x*3, y*3, 7)
    z.push_back(0);
    for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) { z.push_back((x * 3) & 255); z.push_back((y * 3) & 255); z.push_back(7); }
    // (2,0) 2x64 paleta de 2 cores, 1 bpp: índice 1 no 1º pixel, 0 no 2º
    z.push_back(2);
    const uint8_t pal2[6] = {10, 20, 30, 200, 100, 50};
    z.insert(z.end(), pal2, pal2 + 6);
    for (int y = 0; y < 64; y++) z.push_back(0x80);
    // (0,1) 64x6 RLE simples: 100 de (1,2,3) + 284 de (4,5,6)
    z.push_back(128);
    z.push_back(1); z.push_back(2); z.push_back(3); z.push_back(99);
    z.push_back(4); z.push_back(5); z.push_back(6); z.push_back(255); z.push_back(28);
    // (1,1) 64x6 RLE com paleta de 3: 200 do 0, 1 do 1, 183 do 2
    z.push_back(128 + 3);
    const uint8_t pal3[9] = {9, 9, 9, 8, 8, 8, 7, 7, 7};
    z.insert(z.end(), pal3, pal3 + 9);
    z.push_back(0x80 | 0); z.push_back(199);
    z.push_back(1);
    z.push_back(0x80 | 2); z.push_back(182);
    // (2,1) 2x6 paleta de 5 (4 bpp)
    z.push_back(5);
    const uint8_t pal5[15] = {1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 5};
    z.insert(z.end(), pal5, pal5 + 15);
    for (int r = 0; r < 6; r++) z.push_back((uint8_t)(((r % 5) << 4) | ((r + 1) % 5)));
    Bytes packed = zenc.pack(z);
    Bytes u2;
    u2.push_back(0); u2.push_back(0); p16(u2, 1);
    rectHdr(u2, 0, 0, 130, 70, 16);
    p32(u2, packed.size());
    u2.insert(u2.end(), packed.begin(), packed.end());
    s.wr(u2);
    if (!serverWaitRequest(s)) return;

    // Atualização 3: ZRLE 10x10 sólido em (5,5) — testa continuidade do fluxo zlib
    waitGate(2);
    Bytes z3 = {1, 50, 60, 70};
    Bytes packed3 = zenc.pack(z3);
    Bytes u3;
    u3.push_back(0); u3.push_back(0); p16(u3, 1);
    rectHdr(u3, 5, 5, 10, 10, 16);
    p32(u3, packed3.size());
    u3.insert(u3.end(), packed3.begin(), packed3.end());
    s.wr(u3);
    if (!serverWaitRequest(s)) return;

    // Atualização 4: DesktopSize 100x50
    waitGate(3);
    Bytes u4;
    u4.push_back(0); u4.push_back(0); p16(u4, 1);
    rectHdr(u4, 0, 0, 100, 50, -223);
    s.wr(u4);
    // fica até o cliente fechar
    uint8_t tmp[64];
    while (s.rd(tmp, 1)) {}
  });

  Obs obs;
  rfb::Client c(obs.callbacks());
  c.start("127.0.0.1", srv.port, "segredo");

  CHECK(obs.waitFor([&] { return obs.state == rfb::State::Active; }));
  CHECK(obs.rw == 130 && obs.rh == 70);

  CHECK(obs.waitFor([&] { return obs.frames >= 1 && obs.bells >= 1; }));
  CHECK(is(pixelAt(c, 0, 0), 255, 0, 0));
  CHECK(is(pixelAt(c, 1, 0), 0, 255, 0));
  CHECK(is(pixelAt(c, 0, 1), 0, 0, 255));
  CHECK(is(pixelAt(c, 1, 1), 10, 20, 30));
  CHECK(is(pixelAt(c, 10, 10), 255, 0, 0));   // CopyRect
  CHECK(is(pixelAt(c, 11, 11), 10, 20, 30));
  CHECK(obs.cursors == 1 && obs.cursor.width == 2 && obs.cursor.height == 2);
  CHECK(obs.cursor.hotX == 1 && obs.cursor.hotY == 1);
  CHECK(obs.cursor.rgba.size() == 16);
  if (obs.cursor.rgba.size() == 16) {
    CHECK(obs.cursor.rgba[3] == 255 && obs.cursor.rgba[7] == 0);    // linha 0: 1º visível, 2º oculto
    CHECK(obs.cursor.rgba[11] == 0 && obs.cursor.rgba[15] == 255);  // linha 1: 2º visível
    CHECK(obs.cursor.rgba[0] == 1 && obs.cursor.rgba[12] == 11);
  }

  gate = 1;
  CHECK(obs.waitFor([&] { return obs.frames >= 2; }));
  CHECK(is(pixelAt(c, 5, 5), 255, 0, 0));          // tile sólido
  CHECK(is(pixelAt(c, 64 + 3, 2), 9, 6, 7));        // tile cru: (3*3, 2*3, 7)
  CHECK(is(pixelAt(c, 128, 0), 200, 100, 50));      // paleta 1bpp, índice 1
  CHECK(is(pixelAt(c, 129, 0), 10, 20, 30));        // índice 0
  CHECK(is(pixelAt(c, 0, 64), 1, 2, 3));            // RLE: início
  CHECK(is(pixelAt(c, 35, 65), 1, 2, 3));           // pixel 99 do tile = linha 1, coluna 35
  CHECK(is(pixelAt(c, 36, 65), 4, 5, 6));           // pixel 100
  CHECK(is(pixelAt(c, 63, 69), 4, 5, 6));           // último
  CHECK(is(pixelAt(c, 64, 64), 9, 9, 9));           // RLE c/ paleta: início
  CHECK(is(pixelAt(c, 64 + 8, 64 + 3), 8, 8, 8));   // pixel 200 = linha 3, coluna 8
  CHECK(is(pixelAt(c, 64 + 9, 64 + 3), 7, 7, 7));   // pixel 201
  CHECK(is(pixelAt(c, 128, 64), 2, 2, 2) == false); // linha 0 do tile 5bpp: A=0,B=1
  CHECK(is(pixelAt(c, 128, 64), 1, 1, 1));
  CHECK(is(pixelAt(c, 129, 64), 2, 2, 2));
  CHECK(is(pixelAt(c, 128, 65), 2, 2, 2));
  CHECK(is(pixelAt(c, 129, 65), 3, 3, 3));

  gate = 2;
  CHECK(obs.waitFor([&] { return obs.frames >= 3; }));
  CHECK(is(pixelAt(c, 5, 5), 50, 60, 70));
  CHECK(is(pixelAt(c, 14, 14), 50, 60, 70));
  CHECK(is(pixelAt(c, 15, 15), 255, 0, 0));

  gate = 3;
  CHECK(obs.waitFor([&] { return obs.frames >= 4 && obs.resizes >= 2; }));
  CHECK(obs.rw == 100 && obs.rh == 50);
  int fw = 0, fh = 0;
  c.withFrame([&](const uint8_t*, int w, int h, const rfb::DirtyInfo& d) { fw = w; fh = h; CHECK(d.full); });
  CHECK(fw == 100 && fh == 50);

  c.stop();
  CHECK(obs.exited.load());
  CHECK(c.state() == rfb::State::Disconnected);
}

static void testWrongPassword() {
  std::printf("[senha errada]\n");
  FakeServer srv("certa", [&](FakeServer& s) { serverHandshake(s, 64, 64); });
  Obs obs;
  rfb::Client c(obs.callbacks());
  c.start("127.0.0.1", srv.port, "errada");
  CHECK(obs.waitFor([&] { return obs.state == rfb::State::Error; }));
  CHECK(obs.err == rfb::ErrorCode::Auth);
  c.stop();
}

static void testMalformed() {
  std::printf("[dados malformados]\n");
  // retângulo Raw fora da tela
  {
    FakeServer srv("x", [&](FakeServer& s) {
      if (!serverHandshake(s, 64, 64)) return;
      Bytes u = {0, 0};
      p16(u, 1);
      rectHdr(u, 60, 60, 60000, 60000, 0);
      s.wr(u);
      uint8_t t[16];
      while (s.rd(t, 1)) {}
    });
    Obs obs;
    rfb::Client c(obs.callbacks());
    c.start("127.0.0.1", srv.port, "x");
    CHECK(obs.waitFor([&] { return obs.state == rfb::State::Error; }));
    CHECK(obs.err == rfb::ErrorCode::Protocol);
    c.stop();
  }
  // encoding desconhecido
  {
    FakeServer srv("x", [&](FakeServer& s) {
      if (!serverHandshake(s, 64, 64)) return;
      Bytes u = {0, 0};
      p16(u, 1);
      rectHdr(u, 0, 0, 1, 1, 7);
      s.wr(u);
      uint8_t t[16];
      while (s.rd(t, 1)) {}
    });
    Obs obs;
    rfb::Client c(obs.callbacks());
    c.start("127.0.0.1", srv.port, "x");
    CHECK(obs.waitFor([&] { return obs.state == rfb::State::Error; }));
    CHECK(obs.err == rfb::ErrorCode::Protocol);
    c.stop();
  }
  // ZRLE com índice de paleta inválido e dados truncados
  {
    ZEnc zenc;
    FakeServer srv("x", [&](FakeServer& s) {
      if (!serverHandshake(s, 64, 64)) return;
      Bytes z = {3, 1, 1, 1, 2, 2, 2, 3, 3, 3, 0xC0};  // paleta de 3 cores (2 bpp): 1º pixel usa índice 3 -> inválido
      Bytes pk = zenc.pack(z);
      Bytes u = {0, 0};
      p16(u, 1);
      rectHdr(u, 0, 0, 4, 1, 16);
      p32(u, pk.size());
      u.insert(u.end(), pk.begin(), pk.end());
      s.wr(u);
      uint8_t t[16];
      while (s.rd(t, 1)) {}
    });
    Obs obs;
    rfb::Client c(obs.callbacks());
    c.start("127.0.0.1", srv.port, "x");
    CHECK(obs.waitFor([&] { return obs.state == rfb::State::Error; }));
    CHECK(obs.err == rfb::ErrorCode::Protocol);
    c.stop();
  }
  // servidor fecha no meio: erro de rede
  {
    FakeServer srv("x", [&](FakeServer& s) { serverHandshake(s, 64, 64); });
    Obs obs;
    rfb::Client c(obs.callbacks());
    c.start("127.0.0.1", srv.port, "x");
    CHECK(obs.waitFor([&] { return obs.state == rfb::State::Error; }));
    CHECK(obs.err == rfb::ErrorCode::Network);
    c.stop();
  }
}

static void testRefused() {
  std::printf("[conexão recusada / stop durante conexão]\n");
  Obs obs;
  rfb::Client c(obs.callbacks());
  c.start("127.0.0.1", 1, "");  // porta 1: ninguém escutando
  CHECK(obs.waitFor([&] { return obs.state == rfb::State::Error; }));
  CHECK(obs.err == rfb::ErrorCode::Network);
  c.stop();
  // stop imediato logo após start não deve travar
  Obs obs2;
  rfb::Client c2(obs2.callbacks());
  c2.start("127.0.0.1", 1, "");
  c2.stop();
  CHECK(obs2.exited.load());
}

static void testInput() {
  std::printf("[entrada: ponteiro e teclado chegam ao servidor]\n");
  std::mutex mu;
  Bytes got;
  FakeServer srv("x", [&](FakeServer& s) {
    if (!serverHandshake(s, 64, 64)) return;
    uint8_t b[14];
    if (!s.rd(b, 14)) return;  // 6 (ponteiro) + 8 (tecla)
    std::lock_guard<std::mutex> l(mu);
    got.assign(b, b + 14);
  });
  Obs obs;
  rfb::Client c(obs.callbacks());
  c.start("127.0.0.1", srv.port, "x");
  CHECK(obs.waitFor([&] { return obs.state == rfb::State::Active; }));
  c.sendPointer(300, 200, 5);
  c.sendKey(0x01000041, true);
  for (int i = 0; i < 40; i++) {
    { std::lock_guard<std::mutex> l(mu); if (!got.empty()) break; }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  std::lock_guard<std::mutex> l(mu);
  const uint8_t exp[14] = {5, 5, 0x01, 0x2C, 0x00, 0xC8, 4, 1, 0, 0, 0x01, 0x00, 0x00, 0x41};
  CHECK(got.size() == 14 && std::memcmp(got.data(), exp, 14) == 0);
}

int main() {
  testDes();
  testSession();
  testWrongPassword();
  testMalformed();
  testRefused();
  testInput();
  std::printf("\n%d verificações, %d falhas\n", g_checks, g_fail);
  return g_fail == 0 ? 0 : 1;
}
