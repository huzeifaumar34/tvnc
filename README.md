# TVNC

Cliente VNC para Android, pensado para usar com o servidor VNC do **Termux**.
Núcleo do protocolo RFB escrito do zero em C++17; interface em Kotlin + Jetpack Compose;
renderização com OpenGL ES 2.0. Licença: Apache-2.0.

> **Estado: fase 1 (v1).** O núcleo C++ tem testes automáticos e passa. A parte Android
> (Kotlin, JNI, interface) foi escrita mas **ainda não foi compilada nem rodada em aparelho**:
> é provável que o primeiro build peça pequenos ajustes.

## O que a v1 faz

- Conexões salvas (senha criptografada com o Android Keystore) e atalho "Termux (localhost:5901)".
- Protocolo RFB 3.3 / 3.7 / 3.8, autenticação VNC (senha) ou nenhuma.
- Encodings: Raw, CopyRect, ZRLE; pseudo-encodings Cursor, DesktopSize, LastRect.
- Zoom (pinça), deslocamento e ajuste à tela, tudo na GPU.
- Dois modos de ponteiro: **toque direto** e **touchpad**.
- Teclado virtual (com acentos) e barra de teclas especiais (Esc, Tab, Ctrl/Alt/Shift/Super "grudentes", setas, F1–F12...).
- Suporte básico a teclado físico, tela cheia, manter tela ligada, tela de ajuda para configurar o Termux.

### Gestos

| Gesto | Toque direto | Touchpad |
|---|---|---|
| Toque | Clique esquerdo | Clique esquerdo (no cursor) |
| Toque longo | Clique direito | — |
| Arrastar 1 dedo | Arrasta com o botão esquerdo | Move o cursor |
| Toque + toque e segurar | — | Arrasta com o botão esquerdo |
| Toque com 2 dedos | — | Clique direito |
| 2 dedos arrastando | Rolagem (ou move a visão, se houver zoom) | idem |
| Pinça | Zoom | Zoom |

## Estrutura

```
core/        Núcleo RFB em C++ puro (sem Android) + testes
app/         App Android (Kotlin) e ponte JNI (app/src/main/cpp)
docs/        Documento de projeto
```

## Testar o núcleo (PC ou Termux)

Precisa de `g++` e `zlib` (no Termux: `pkg install clang zlib`; defina `CXX=clang++`).

```
sh core/run_tests.sh
```

Os testes sobem um servidor VNC falso em localhost e verificam handshake, autenticação,
decodificadores (Raw, CopyRect, ZRLE, Cursor, DesktopSize), entrada e tratamento de dados malformados.

## Compilar o APK

Requisitos: JDK 17, Android Studio (ou Android SDK 35 + NDK + CMake 3.22.1 pelo SDK Manager).

1. Abra a pasta no **Android Studio** (ele baixa o Gradle 8.10.2 sozinho), ou gere o wrapper uma vez
   com `gradle wrapper --gradle-version 8.10.2` e use `./gradlew`.
2. `./gradlew assembleDebug` → `app/build/outputs/apk/debug/app-debug.apk`
3. ABIs geradas: `arm64-v8a` e `armeabi-v7a`.

O build `release` é assinado com a chave definida nos GitHub Secrets `KEYSTORE_BASE64`, `KEYSTORE_PASSWORD`, `KEY_ALIAS` e `KEY_PASSWORD` (sem eles, cai na chave de debug).

### Pelo GitHub Actions

O workflow `.github/workflows/build.yml` roda os testes do núcleo e gera os APKs (debug e release).
Basta enviar o projeto para um repositório; o APK aparece em **Actions → execução → Artifacts → tvnc-apk**.

## Servidor no Termux

Veja a tela **Ajuda** dentro do app. Resumo:

```
pkg install x11-repo
pkg install tigervnc xfce4
vncpasswd
vncserver -localhost -geometry 1280x720 -depth 24
```

Depois conecte em `localhost:5901`.

## Limitações conhecidas da v1

- Tela remota maior que o limite de textura da GPU (geralmente 4096 px) não é exibida; o app avisa.
  Use uma resolução menor no servidor.
- Sem clipboard compartilhado, Tight/JPEG, TLS/SSH e múltiplas sessões (planejados para v2/v3).
- Só português.
