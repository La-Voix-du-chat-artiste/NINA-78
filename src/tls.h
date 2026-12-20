#ifndef SP_TLS_H
#define SP_TLS_H

#include <stddef.h>
#include <sys/types.h>

/* CP-82 : surface TLS minimale (client + serveur). Le build par defaut
 * n'inclut pas OpenSSL : toutes les fonctions renvoient alors un echec
 * propre (sp_tls_available() == 0) et le binaire reste inchange. */
int sp_tls_available(void);
int sp_tls_server_new(const char *cert_file, const char *key_file);
int sp_tls_accept(int ctx_handle, int fd);
int sp_tls_client_start(int fd, const char *host, const char *ca_file);

int sp_tls_is_active(int fd);
ssize_t sp_tls_read(int fd, void *buf, size_t max);
ssize_t sp_tls_write(int fd, const void *buf, size_t len);
int sp_tls_pending(int fd);
void sp_tls_close(int fd);
const char *sp_tls_last_error(void);

#endif
