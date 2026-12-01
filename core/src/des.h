// DES mínimo, usado apenas na autenticação "VNC Authentication" do RFB.
#pragma once
#include <cstdint>
#include <string>

namespace rfb {

// Cifra um bloco de 8 bytes com DES (ECB). `key` tem 8 bytes (bits de paridade ignorados).
void desEncryptBlock(const uint8_t key[8], const uint8_t in[8], uint8_t out[8]);

// Calcula a resposta ao desafio de 16 bytes do servidor.
// A chave é a senha (máx. 8 bytes, completada com zeros) com os bits de cada byte invertidos.
void vncAuthResponse(const uint8_t challenge[16], const std::string& password, uint8_t out[16]);

}  // namespace rfb
