#include "gpio_rpi.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define GPIO_BLOCK_SIZE 4096
#define GPFSEL(n) ((n) / 10)        /* índice (palavras de 32 bits) */
#define GPSET0    (0x1C / 4)
#define GPCLR0    (0x28 / 4)

int gpio_out_open(gpio_out_t *g, int pin, int simulate)
{
    memset(g, 0, sizeof(*g));
    g->pin = pin;
    g->sim = simulate;
    if (pin < 0 || pin > 27) {
        fprintf(stderr, "[gpio] pino BCM inválido: %d\n", pin);
        return -1;
    }
    if (simulate) {
        fprintf(stderr, "[gpio] modo SIMULADO (GPIO%d não será acionado)\n", pin);
        return 0;
    }
    int fd = open("/dev/gpiomem", O_RDWR | O_SYNC | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "[gpio] não abriu /dev/gpiomem: %s "
                "(usuário está no grupo 'gpio'? é uma Raspberry Pi 1-4?)\n", strerror(errno));
        return -1;
    }
    void *m = mmap(NULL, GPIO_BLOCK_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) {
        fprintf(stderr, "[gpio] mmap falhou: %s\n", strerror(errno));
        return -1;
    }
    g->reg = (volatile unsigned *)m;

    /* nível baixo ANTES de virar saída: buzzer não dá estalo no boot */
    g->reg[GPCLR0] = 1u << pin;
    unsigned shift = (pin % 10) * 3;
    unsigned v = g->reg[GPFSEL(pin)];
    v &= ~(7u << shift);
    v |=  (1u << shift);                   /* 001 = saída */
    g->reg[GPFSEL(pin)] = v;
    g->reg[GPCLR0] = 1u << pin;
    g->level = 0;
    fprintf(stderr, "[gpio] GPIO%d configurado como saída (registradores)\n", pin);
    return 0;
}

void gpio_out_write(gpio_out_t *g, int value)
{
    value = value ? 1 : 0;
    if (g->reg) {
        if (value) g->reg[GPSET0] = 1u << g->pin;
        else       g->reg[GPCLR0] = 1u << g->pin;
    }
    g->level = value;
}

void gpio_out_close(gpio_out_t *g)
{
    if (g->reg) {
        g->reg[GPCLR0] = 1u << g->pin;     /* buzzer desligado ao sair */
        unsigned shift = (g->pin % 10) * 3;
        g->reg[GPFSEL(g->pin)] &= ~(7u << shift);   /* volta a ser entrada */
        munmap((void *)g->reg, GPIO_BLOCK_SIZE);
        g->reg = NULL;
    }
    g->level = 0;
}
