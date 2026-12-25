/* Cliente TLS 1.3 minimo (porte do tls13.zig): TLS_CHACHA20_POLY1305_SHA256,
 * X25519, e um unico certificado aceito (comparado byte a byte) cuja chave
 * Ed25519 confere o CertificateVerify. Sem datas, sem cadeia, sem retomada.
 * O ClientHello e o mesmo do rtun/wsudp em Zig: na rede nada muda.
 * Le um registro inteiro por vez: nada fica escondido do poll() alem do
 * texto claro ja decifrado (tls_pending). */
#ifndef NTUN_TLS13_H
#define NTUN_TLS13_H

#include <stddef.h>
#include <stdint.h>

#define TLS_MAX_PLAIN  16384
#define TLS_MAX_RECORD (TLS_MAX_PLAIN + 256)
#define TLS_HS_MAX     8192 /* handshake messages joined at once (Certificate included) */

typedef struct {
	int      fd;
	uint8_t  ckey[32], civ[12], csec[32];
	uint8_t  skey[32], siv[12], ssec[32];
	uint64_t cseq, sseq;
	size_t   pos, len; /* texto claro em rec[pos..len] */
	size_t   got;      /* bytes ja recebidos do registro em rec (leitura retomavel) */
	uint8_t  rec[5 + TLS_MAX_RECORD];
	/* per connection, so that no memory is taken until a connection is made
	 * (allocate the tls_conn when needed): out holds the record being sealed;
	 * during tls_handshake the same memory joins the server's handshake
	 * messages, which are all consumed before the first record is sealed */
	union {
		uint8_t out[5 + TLS_MAX_PLAIN + 1 + 16];
		uint8_t hs[TLS_HS_MAX];
	} buf;
} tls_conn;

/* tls_read: nada chegou ainda (prazo do socket, SO_RCVTIMEO); o que veio
 * de um registro incompleto fica guardado e a proxima chamada continua */
#define TLS_AGAIN (-2)
/* tls_read: the server closed the connection (end of the TCP stream or close_notify) */
#define TLS_CLOSED (-3)

/* handshake bloqueante sobre um socket ja conectado; deadline em x_now().
 * Devolve 0 ou uma mensagem de erro curta. */
const char *tls_handshake(tls_conn *c, int fd, const char *host,
                          const uint8_t *cert, size_t cert_len,
                          const uint8_t cert_key[32], long deadline);
int  tls_write(tls_conn *c, const uint8_t *d, size_t n); /* 0 ou -1 */
/* le ate n bytes de dados; 0 = registro so de controle (nao e fim);
 * TLS_AGAIN = prazo do socket sem registro completo; TLS_CLOSED or -1 (error) = conexao acabou */
long tls_read(tls_conn *c, uint8_t *out, size_t n);
static inline int tls_pending(const tls_conn *c) { return c->pos < c->len; }

#endif
