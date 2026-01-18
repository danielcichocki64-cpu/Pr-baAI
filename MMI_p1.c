/* ========================================================================
        Projekt: Zdalny pomiar czasu – 12 minut – UART + LED
        Opis: Obsługa timera, UART, dwóch przycisków oraz wyświetlacza.
        Brajan Gąbka, Daniel Cichocki
   ======================================================================== */

#define F_CPU 16000000UL   // Częstotliwość pracy mikrokontrolera

#include <avr/io.h>
#include <util/delay.h>
#include <stdio.h>
#include <avr/interrupt.h>

/* UART
   Konfiguracja UART: 9600 bps, 8 bitów danych, brak parzystości, 1 stop bit. */

#define USART_BAUDRATE 9600UL
#define BAUD_PRESCALE (((F_CPU / (USART_BAUDRATE * 16UL))) - 1)

/* Inicjalizacja UART */
void UART_init(void)
{
    UCSRB |= (1 << RXEN) | (1 << TXEN);      // Włączenie nadajnika i odbiornika

    UCSRC |= (1 << URSEL) | (1 << UCSZ0) | (1 << UCSZ1);                 // |Dostęp do UCSRC|  8-bitowa ramka danych   

    UBRRL = (uint8_t)BAUD_PRESCALE;         // Niższy bajt preskalera
    UBRRH = (uint8_t)(BAUD_PRESCALE >> 8);  // Wyższy bajt preskalera
}

/* Wysyłanie pojedynczego znaku */
void UART_TxChar(char ch)
{
    while (!(UCSRA & (1 << UDRE)));  // Oczekiwanie na pusty bufor nadajnika
    UDR = ch;                        // Wysłanie znaku
}

/* Wysyłanie ciągu znaków */
void UART_SendString(const char *str)
{
    while (*str)
        UART_TxChar(*str++);
}

/* Wysyłanie linii tekstu (CR + LF) */
void UART_SendLine(const char *str)
{
    UART_SendString(str);
    UART_TxChar('\r');
    UART_TxChar('\n');
}

/* PRZYCISKI 
   S1 – PD1, S2 – PD3. Wejścia pracują z podciągnięciem do VCC. */

#define S1_PIN 1
#define S2_PIN 3

#define S1_PRESSED() (!(PIND & (1 << S1_PIN)))   // 0 → wciśnięty
#define S2_PRESSED() (!(PIND & (1 << S2_PIN)))

/* TIMER 
   Timer1 w trybie CTC generuje przerwanie co 10 ms.
   100 przerwań = 1 sekunda. */

volatile uint8_t tick_10ms = 0;       // Flaga pojedynczego impulsu 10 ms
volatile uint16_t licznik_10ms = 0;   // Licznik 10 ms → sekunda

ISR(TIMER1_COMPA_vect)
{
    tick_10ms = 1;       // Sygnał że minęło 10 ms
    licznik_10ms++;      // Inkrementacja licznika
}

/* Konfiguracja timera */
void Timer10ms_Init(void)
{
    TCCR1B |= (1 << WGM12);             // Tryb CTC
    OCR1A = 2499;                       // Wartość porównania dla 10 ms
    TCCR1B |= (1 << CS11) | (1 << CS10);// Preskaler 64
    TIMSK  |= (1 << OCIE1A);            // Włączenie przerwania porównania
    sei();                              // Globalne włączenie przerwań
}

/*  LOGIKA STANÓW */

typedef enum {
     STOP = 0, PRACA, PAUZA
 } stan_t;
typedef enum { 
    KIER_PRZOD = 1, KIER_WSTECZ = 2
 } kier_t;

stan_t stan = STOP;
kier_t kier = KIER_PRZOD;

#define MAX_TIME 720           // 12 minut

volatile uint16_t czas_s = 0;  // Zliczany czas w sekundach

uint8_t min_flag = 0;          // Flaga jednorazowego komunikatu "Minimum"
uint8_t max_flag = 0;          // Flaga jednorazowego komunikatu "Maksimum"

/* Obsługa długiego wciśnięcia */
uint16_t s1_press_time = 0;
uint16_t s2_press_time = 0;

uint8_t s1_prev = 0;
uint8_t s2_prev = 0;

#define S2_LONG_PRESS 200  // 2 sekundy

/*  WYŚWIETLACZ LED  */

#define LED_PORT  PORTC
#define LED_DDR   DDRC

#define DIGIT_PORT PORTD
#define DIGIT_DDR  DDRD

const uint8_t DIGIT_LAST = 0b11101000; // BŁĄD POWODUJĄCY RESETOWANIE PULL UP NA  PD 2!!!!!!!!!!

/* Kodowanie segmentów (wspólna anoda → 0 = zapalony segment) */
//			         xabcdefg
#define SEG_P      0b10011000
#define SEG_r      0b11111010
#define SEG_o      0b11100010
#define SEG_PAUSE  0b11001001

uint8_t symbol = SEG_o;

/* Dobór symbolu w zależności od stanu */
void LED_UpdateSymbol(void)
{
    if (stan == PRACA)
        symbol = (kier == KIER_PRZOD) ? SEG_P : SEG_r;
    else if (stan == PAUZA)
        symbol = SEG_PAUSE;
    else
        symbol = SEG_o;
}

/* Wyświetlanie symbolu */
void LED_ShowSymbol(void)
{
    LED_PORT = symbol;      // Ustawienie segmentów
    DIGIT_PORT = DIGIT_LAST;// Aktywacja ostatniej pozycji
}

/*  UART – CZAS  */

void wyswietl_czas(uint16_t s)
{
    char buf[32];
    sprintf(buf, "czas: %umin %usek", s / 60, s % 60);
    UART_SendLine(buf);
}

/* RESET  */

void reset_pomiaru(void)
{
    czas_s = 0;
    kier = KIER_PRZOD;
    stan = STOP;
    min_flag = 0;
    max_flag = 0;
    LED_UpdateSymbol();
}

/*  MAIN  */

int main(void)
{
    /* Konfiguracja wyświetlacza */
    LED_DDR = 0xFF;
    LED_PORT = 0xFF;      // Wyłączenie segmentów

    DIGIT_DDR |= 0xF0;    // Wyświetlacz jako wyjście
    DIGIT_PORT = 0xFF;

    /* Konfiguracja wejść S1 i S2 */
    DDRD &= ~((1 << S1_PIN) | (1 << S2_PIN));
    PORTD |= (1 << S1_PIN) | (1 << S2_PIN);  // Pull-up

    UART_init();
    Timer10ms_Init();

    reset_pomiaru();
    UART_SendLine("START programu");

    /* Pętla główna */
    while (1)
    {
        /* Obsługa timera 10 ms */
        if (tick_10ms)
        {
            tick_10ms = 0;

            if (S1_PRESSED()) 
            {
                 s1_press_time++; //czas trzymania s1
            }
               
            else 
            {
                s1_press_time = 0;
            }

            if (S2_PRESSED())
            {
                s2_press_time++;//czas trzymania s2
            }
               
            else
            {
                s2_press_time = 0;
            }
             

            if (licznik_10ms >= 100)   // 1 sekunda
            {
                licznik_10ms = 0;

                if (stan == PRACA)
                {
                    /* Zliczanie w przód */
                    if (kier == KIER_PRZOD)
                    {
                        if (czas_s < MAX_TIME)
                        {
                            czas_s++;
                            if (czas_s == MAX_TIME && !max_flag)
                            {
                                UART_SendLine("Maksimum");
                                max_flag = 1;
                            }
                        }
                    }

                    /* Zliczanie wstecz */
                    else if (kier == KIER_WSTECZ && czas_s > 0)
                    {
                        czas_s--;
                        if (czas_s == 0 && !min_flag)
                        {
                            UART_SendLine("Minimum");
                            min_flag = 1;
                        }
                    }

                    /* Reset flag granicznych */
                    if (czas_s < MAX_TIME)
                    {
                        max_flag = 0;
                    } 
                    if (czas_s > 0)   
                    {
                          min_flag = 0;
                    }   

                    wyswietl_czas(czas_s);
                }
            }
        }

        /* --------------------------- S1 – Start/Pauza ---------------------- */
        if (S1_PRESSED() && !s1_prev)
        {
            _delay_ms(25);  // Odbicie styków
            if (S1_PRESSED())
                s1_prev = 1;
        }

        if (!S1_PRESSED() && s1_prev)
        {
            s1_prev = 0;

            if (stan == PRACA)
            {
                stan = PAUZA;
                UART_SendLine("S1 - Pauza");
            }
            else
            {
                stan = PRACA;
                UART_SendLine("S1 - Praca");
            }

            LED_UpdateSymbol();
        }

        /* ----------------------- S2 – Kierunek / Stop ---------------------- */
        if (S2_PRESSED() && !s2_prev)
        {
            _delay_ms(25);
            if (S2_PRESSED())
                s2_prev = 1;
        }

        if (!S2_PRESSED() && s2_prev)
        {
            s2_prev = 0;

            /* Długie wciśnięcie = zatrzymanie i reset */
            if (s2_press_time >= S2_LONG_PRESS)
            {
                UART_SendLine("S2 - Stop");
                reset_pomiaru();
            }
            else
            {
                /* Zmiana kierunku */
                if (kier == KIER_PRZOD)
                {
                    kier = KIER_WSTECZ;
                    UART_SendLine("S2 - Odliczanie wsteczne");
                }
                else
                {
                    kier = KIER_PRZOD;
                    UART_SendLine("S2 - Odliczanie normalne");
                }
            }
            LED_UpdateSymbol();
        }

        /* --------------------------- Wyświetlacz ---------------------------- */
        LED_ShowSymbol();
    }
}
