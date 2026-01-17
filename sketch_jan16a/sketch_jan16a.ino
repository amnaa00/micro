#include "stm32f10x.h"
#include <stdint.h>
#include <stdbool.h>

/* =========================
   PIN MAP (AS IN YOUR SCHEMATIC)
   =========================
   ENTRY button: PA0 (active-low)
   EXIT  button: PA1 (active-low)

   Segments: PA2..PA8 = A..G
   Digit select (commons): PA9=SEG1, PA10=SEG2, PA11=SEG3

   LEDs:
   Green: PB0 (active-high)
   Red:   PB2 (active-high)
*/

/* =========================
   DISPLAY TYPE SETTINGS
   =========================
   If your digit common pin must be driven HIGH to turn that digit ON, set DIG_ACTIVE_HIGH=1.
   If your segment pins must be driven HIGH to light a segment, set SEG_ACTIVE_HIGH=1.

   Common cathode (typical): DIG_ACTIVE_HIGH=1, SEG_ACTIVE_HIGH=1
   Common anode (typical):   DIG_ACTIVE_HIGH=0, SEG_ACTIVE_HIGH=0
*/
#define DIG_ACTIVE_HIGH  1
#define SEG_ACTIVE_HIGH  1

/* =========================
   GPIO BIT POSITIONS
   ========================= */
#define ENTRY_PIN   0
#define EXIT_PIN    1

#define SEG_A_PIN   2
#define SEG_B_PIN   3
#define SEG_C_PIN   4
#define SEG_D_PIN   5
#define SEG_E_PIN   6
#define SEG_F_PIN   7
#define SEG_G_PIN   8

#define DIG1_PIN    9
#define DIG2_PIN    10
#define DIG3_PIN    11

#define LED_G_PIN   0   // PB0
#define LED_R_PIN   2   // PB2

#define SEG_MASK    (0x7Fu << SEG_A_PIN)               // PA2..PA8 (7 bits)
#define DIG_MASK    ((1u<<DIG1_PIN)|(1u<<DIG2_PIN)|(1u<<DIG3_PIN))

#define SEG_FIRST 2
#define DIG_LAST  11


/* =========================
   7-SEG BITPATTERNS (a..g)
   Bit0=a,1=b,...6=g
   ========================= */
static const uint8_t DIGITS_0_9[10] = {
    0x3F, //0: a b c d e f
    0x06, //1: b c
    0x5B, //2: a b d e g
    0x4F, //3: a b c d g
    0x66, //4: b c f g
    0x6D, //5: a c d f g
    0x7D, //6: a c d e f g
    0x07, //7: a b c
    0x7F, //8: a b c d e f g
    0x6F  //9: a b c d f g
};

/* Approx letters on 7-seg */
#define SEG_LET_G   0x3D  // a c d e f
#define SEG_LET_F   0x71  // a e f g
#define SEG_LET_U   0x3E  // b c d e f
#define SEG_LET_L   0x38  // d e f
#define SEG_BLANK   0x00

/* =========================
   1ms TIME BASE (SysTick)
   ========================= */
static volatile uint32_t g_ms = 0;
void SysTick_Handler(void){ g_ms++; }
static inline uint32_t millis(void){ return g_ms; }

/* =========================
   SIMPLE HELPERS (ODR/IDR)
   ========================= */
static inline void led_green_on(void) { GPIOB->ODR |=  (1u<<LED_G_PIN); }
static inline void led_green_off(void){ GPIOB->ODR &= ~(1u<<LED_G_PIN); }
static inline void led_red_on(void)   { GPIOB->ODR |=  (1u<<LED_R_PIN); }
static inline void led_red_off(void)  { GPIOB->ODR &= ~(1u<<LED_R_PIN); }

static inline bool entry_pressed(void){ return (GPIOA->IDR & (1u<<ENTRY_PIN)) == 0u; } // active-low
static inline bool exit_pressed(void) { return (GPIOA->IDR & (1u<<EXIT_PIN )) == 0u; } // active-low

/* =========================
   DISPLAY BUFFER (3 digits)
   Each element is 7-bit pattern a..g
   ========================= */
static volatile uint8_t disp[3] = {SEG_BLANK, SEG_BLANK, SEG_BLANK};

/* Convert 7-bit pattern to actual PA2..PA8 bits (respect SEG_ACTIVE_HIGH) */
static void set_segments(uint8_t patt7)
{
    uint32_t bits = ((uint32_t)patt7) << SEG_A_PIN;  // align to PA2..PA8

    if (!SEG_ACTIVE_HIGH) {
        bits = (~bits) & SEG_MASK;                   // invert only those bits
    }

    /* Clear then set segment bits using ODR */
    GPIOA->ODR = (GPIOA->ODR & ~SEG_MASK) | bits;
}

/* Turn all digits OFF */
static void digits_off(void)
{
#if DIG_ACTIVE_HIGH
    GPIOA->ODR &= ~DIG_MASK;
#else
    GPIOA->ODR |=  DIG_MASK;
#endif
}

/* Turn one digit ON (index 0..2) */
static void digit_on(uint8_t i)
{
    uint32_t pin = (i==0) ? DIG1_PIN : (i==1) ? DIG2_PIN : DIG3_PIN;

#if DIG_ACTIVE_HIGH
    GPIOA->ODR |= (1u<<pin);
#else
    GPIOA->ODR &= ~(1u<<pin);
#endif
}

/* Multiplex refresh: call very often (every 1..3 ms is fine) */
static void display_refresh_step(void)
{
    static uint8_t idx = 0;

    digits_off();
    set_segments(disp[idx]);
    digit_on(idx);

    idx++;
    if (idx >= 3) idx = 0;
}

/* Put a number 0..999 on display (no leading blanks here, simple) */
static void show_number_3digits(uint16_t n)
{
    uint16_t hundreds = (n / 100) % 10;
    uint16_t tens     = (n / 10)  % 10;
    uint16_t ones     = (n % 10);

    disp[0] = DIGITS_0_9[hundreds];
    disp[1] = DIGITS_0_9[tens];
    disp[2] = DIGITS_0_9[ones];
}

/* Show "G01" for startup */
static void show_G01(void)
{
    disp[0] = SEG_LET_G;
    disp[1] = DIGITS_0_9[0];
    disp[2] = DIGITS_0_9[1];
}

/* Scroll FULL: show one letter at a time on all 3 digits */
static void show_full_scroll_step(uint8_t which)
{
    uint8_t c = SEG_LET_F;
    if (which == 1) c = SEG_LET_U;
    if (which == 2) c = SEG_LET_L;
    if (which == 3) c = SEG_LET_L;

    disp[0] = c;
    disp[1] = c;
    disp[2] = c;
}

/* =========================
   GPIO CONFIG (STM32F103)
   ========================= */
static void gpio_init(void)
{
   /* 1) Enable clocks: GPIOA, GPIOB (STM32F4 uses AHB1) */
    RCC->AHB1ENR |= (1u<<0) | (1u<<1);   // GPIOAEN=bit0, GPIOBEN=bit1

    /* Optional tiny delay to let clock start (sometimes recommended) */
    (void)RCC->AHB1ENR;

    /* =========================
       GPIOA: PA0..PA11
       ========================= */

    /* 2) PA0, PA1 as INPUT: MODER=00 */
    GPIOA->MODER &= ~((3u<<(ENTRY_PIN*2)) | (3u<<(EXIT_PIN*2)));

    /* 3) PA0, PA1 with PULL-UP: PUPDR=01 */
    GPIOA->PUPDR &= ~((3u<<(ENTRY_PIN*2)) | (3u<<(EXIT_PIN*2)));
    GPIOA->PUPDR |=  ((1u<<(ENTRY_PIN*2)) | (1u<<(EXIT_PIN*2)));

    /* 4) PA2..PA11 as OUTPUT: MODER=01 */
    for (uint32_t pin = SEG_FIRST; pin <= DIG_LAST; pin++) {
        GPIOA->MODER &= ~(3u<<(pin*2));
        GPIOA->MODER |=  (1u<<(pin*2));
    }

    /* 5) PA2..PA11 output type PUSH-PULL: OTYPER=0 */
    for (uint32_t pin = SEG_FIRST; pin <= DIG_LAST; pin++) {
        GPIOA->OTYPER &= ~(1u<<pin);
    }

    /* 6) PA2..PA11 no pull-up/down: PUPDR=00 */
    for (uint32_t pin = SEG_FIRST; pin <= DIG_LAST; pin++) {
        GPIOA->PUPDR &= ~(3u<<(pin*2));
    }

    /* 7) (Optional) set output speed medium/high so multiplexing is clean */
    for (uint32_t pin = SEG_FIRST; pin <= DIG_LAST; pin++) {
        GPIOA->OSPEEDR &= ~(3u<<(pin*2));
        GPIOA->OSPEEDR |=  (2u<<(pin*2));  // 10 = high speed (you can use 01 as well)
    }

    /* =========================
       GPIOB: LEDs
       ========================= */

    /* 8) PB0, PB2 as OUTPUT: MODER=01 */
    GPIOB->MODER &= ~((3u<<(LED_G_PIN*2)) | (3u<<(LED_R_PIN*2)));
    GPIOB->MODER |=  ((1u<<(LED_G_PIN*2)) | (1u<<(LED_R_PIN*2)));

    /* 9) PUSH-PULL */
    GPIOB->OTYPER &= ~((1u<<LED_G_PIN) | (1u<<LED_R_PIN));

    /* 10) No pull-up/down */
    GPIOB->PUPDR &= ~((3u<<(LED_G_PIN*2)) | (3u<<(LED_R_PIN*2)));

    /* 11) Speed (optional) */
    GPIOB->OSPEEDR &= ~((3u<<(LED_G_PIN*2)) | (3u<<(LED_R_PIN*2)));
    GPIOB->OSPEEDR |=  ((2u<<(LED_G_PIN*2)) | (2u<<(LED_R_PIN*2)));

    /* =========================
       Start state
       ========================= */
    led_green_off();
    led_red_off();
    digits_off();
    set_segments(SEG_BLANK);

}

/* =========================
   MAIN
   ========================= */
int main(void)
{
    gpio_init();

    /* SysTick 1ms (assuming 72 MHz on F103; if different, adjust) */
    SysTick->LOAD = 72000 - 1;
    SysTick->VAL  = 0;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk |
                    SysTick_CTRL_TICKINT_Msk   |
                    SysTick_CTRL_ENABLE_Msk;

    /* Start-up: show G01 for 4 seconds */
    uint32_t t_start = millis();
    while ((millis() - t_start) < 4000u) {
        show_G01();
        display_refresh_step();
        /* tiny delay to reduce flicker in Proteus */
        for (volatile uint32_t i=0; i<2000; i++) { }
    }

    /* Car park spaces */
    uint16_t spaces = 200;

    /* For edge-detect (simple debounce) */
    bool prev_entry = true;
    bool prev_exit  = true;

    /* LED timers */
    uint32_t green_until = 0;
    uint32_t red_until   = 0;

    /* FULL scroll timers */
    uint32_t full_next = 0;
    uint8_t  full_idx  = 0;

    while (1)
    {
        /* Always refresh multiplex display */
        display_refresh_step();

        /* Turn LEDs off after 1s */
        if (green_until && millis() >= green_until) { led_green_off(); green_until = 0; }
        if (red_until   && millis() >= red_until)   { led_red_off();   red_until   = 0; }

        /* Read buttons */
        bool e_now = entry_pressed();
        bool x_now = exit_pressed();

        /* If FULL (spaces==0): scroll F U L L, ignore ENTRY decrement */
        if (spaces == 0)
        {
            if (millis() >= full_next) {
                show_full_scroll_step(full_idx);
                full_idx = (full_idx + 1) & 0x03;      // 0..3
                full_next = millis() + 500u;           // 500 ms per character
            }

            /* Still allow EXIT to increase spaces (car leaves) */
            if (!x_now && prev_exit) {
                spaces = 1;                             // from 0 to 1
                led_red_on();
                red_until = millis() + 1000u;
                full_idx = 0;
                full_next = 0;
            }

            prev_entry = e_now;
            prev_exit  = x_now;
            continue;
        }

        /* Normal mode: show current spaces (000..200) */
        show_number_3digits(spaces);

        /* ENTRY falling-edge (pressed now, not pressed before) */
        if (!e_now && prev_entry) {
            if (spaces > 0) spaces--;
            led_green_on();
            green_until = millis() + 1000u;
        }

        /* EXIT falling-edge */
        if (!x_now && prev_exit) {
            if (spaces < 200) spaces++;
            led_red_on();
            red_until = millis() + 1000u;
        }

        prev_entry = e_now;
        prev_exit  = x_now;

        /* small delay so Proteus behaves nicely */
        for (volatile uint32_t i=0; i<1500; i++) { }
    }
}
