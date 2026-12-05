/*
 * gpio_rpi.h - Saída digital por acesso direto aos registradores do BCM283x
 * via /dev/gpiomem (Raspberry Pi 1/2/3/4; NÃO funciona na Pi 5).
 *
 * Por que não libgpiod: a API mudou entre v1 (Bookworm) e v2 (Trixie) e o
 * número do GPIO no sysfs mudou no kernel 6.6 (GPIO17 virou 529). Os
 * registradores do SoC são estáveis e dão latência de ~ns pro SET/CLR,
 * o que também permite gerar tom por software pra buzzer passivo.
 * /dev/gpiomem não exige root: basta o usuário estar no grupo 'gpio'.
 */
#ifndef GPIO_RPI_H
#define GPIO_RPI_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    volatile unsigned *reg;   /* NULL em modo simulado */
    int pin;
    int sim;                  /* 1 = só imprime (PC / testes) */
    int level;
} gpio_out_t;

int  gpio_out_open(gpio_out_t *g, int bcm_pin, int simulate);
void gpio_out_write(gpio_out_t *g, int value);
void gpio_out_close(gpio_out_t *g);

#ifdef __cplusplus
}
#endif

#endif
