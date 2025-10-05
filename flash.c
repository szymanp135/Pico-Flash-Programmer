/*
 * Raspberry Pi Pico based double chip SST39SF020 flash memory programmer
 * Paweł Szymański 06.2025 - rev. 10.2025
 *
 * This program is capable of:
 * - reading data from memory;
 * - erasing data;
 * - writing data from file deliveried over USB
 */

#ifndef PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS
#define PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS (500)
#endif

#include <stdio.h>
#include "pico/stdlib.h"

#define LED 25

#define SLEEP_TIME_US 5
#define INPUT_BUFFER_SIZE 128
#define MEMORY_ADDRESS_SPACE 0x0007FFFF

#define D0 0
#define A0 0
#define A8 8
#define DATA_PINS 0xff << D0
#define ADDR_LOW_PINS 0xff << A0
#define ADDR_HIGH_PINS 0x3ff << A8

#define WE 18
#define OE 19
#define CE_HIGH 20
#define CE_LOW 21
#define BUFFER_CLK 22

#define WE_PIN 1 << WE
#define OE_PIN 1 << OE
#define CE_HIGH_PIN 1 << CE_HIGH
#define CE_LOW_PIN 1 << CE_LOW
#define BUFFER_CLK_PIN 1 << BUFFER_CLK

/* Variable indicating memory endianess used 
 * Global variable usage is justified by non-trivial access to function
 * which uses this variable from main (such access would be needed in
 * case of variable change).
 */
char ENDIAN = 0;

/* Print help page
 *
 * Returns nothing
 *
 * Argument:
 * endian	: Memory endianess used
 */
void print_help(void) {

	printf("Help page\nAvailable commands:\nh - print this page\n"
		"r:n:m - print bytes from memory: from location n to m\n"
		"f - wait for file to be received over serial and write "
		"it to memory\n"
		"e - erase memory\n"
		"m - change memory endianness (current is: %s)\n"
		"s - shut down flash programmer\n", ENDIAN ? "big" : "little");
}

/* Change letter to lowercase
 *
 * Returns lowercased character.
 *
 * Argument:
 * c		: Character to be lowercased
 */
char to_lower(char c) {
	if (c >= 'A' && c <= 'Z') {
		c += 'a' - 'A';
	}
	return c;
}

/* Convert string hexadecimal number to int.
 * Conversion lasts till first non-hexadecimal digit or end of string
 * encountered
 * If endptr is not null then write string end pointer to *endptr.
 *
 * Returns result of conversion.
 *
 * Argument:
 * str		: String to be converted
 * endptr	: (Output) Pointer to character where conversion stopped
 */
int hexstr2int(char* str, char** endptr) {

	int result = 0;
	char c = 0;

	while(*str) {

		c = to_lower(*str);
		if(c >= '0' && c <= '9')
			c -= '0';
		else if(c >= 'a' && c <= 'f')
			c -= 'a' - 10;
		else
			break;

		result = (result << 4) + c;
		str++;
	}

	if(endptr)
		*endptr = str;

	return result;
}

/* Initialize gpios, turn on pull-ups on control pins, put appropriate
 * levels on gpios, set gpios directions */
void flash_gpio_init(void) {

	/* Initialize LED */
	gpio_init(LED);
	gpio_put(LED, 0);
	gpio_set_dir(LED, GPIO_OUT);

	/* Initialize gpios */
	gpio_init_mask(BUFFER_CLK_PIN | WE_PIN | OE_PIN | CE_HIGH_PIN | CE_LOW_PIN
		| ADDR_HIGH_PINS | ADDR_LOW_PINS | DATA_PINS); //gpio_init_mask(0x007FFFFF);

	/* Turn pull-up resistors on control pins */
	gpio_pull_up(WE);
	gpio_pull_up(OE);
	gpio_pull_up(CE_HIGH);
	gpio_pull_up(CE_LOW);
	gpio_pull_down(BUFFER_CLK);

	/* Set data/address lines low while control lines high
	 * Bit set to 0 is low; set to 1 i high */
	gpio_put_masked(BUFFER_CLK_PIN | WE_PIN | OE_PIN | CE_HIGH_PIN |
		CE_LOW_PIN | ADDR_HIGH_PINS | ADDR_LOW_PINS | DATA_PINS,
		WE_PIN | OE_PIN | CE_HIGH_PIN | CE_LOW_PIN);

	/* Set gpios directories; gpios 0-7 are set as input to set them into
	 * high-impedance mode to prevent shorting circuit in case memory turns
	 * its pins on
	 * Bit set to 0 means input; set to 1 means output */
	gpio_set_dir_masked(BUFFER_CLK_PIN | WE_PIN | OE_PIN | CE_HIGH_PIN | CE_LOW_PIN
		| ADDR_HIGH_PINS | ADDR_LOW_PINS | DATA_PINS,
		BUFFER_CLK_PIN | WE_PIN | OE_PIN | CE_HIGH_PIN | CE_LOW_PIN
		| ADDR_HIGH_PINS | ADDR_LOW_PINS);
}

/* Write 'value' to address low buffer 
 *
 * Returns nothing.
 *
 * Argument:
 * value	: value to be writen to buffer
 */
void flash_write_buffer(uint8_t value) {

	/* Put 0 to clock pin */
	gpio_put(BUFFER_CLK, 0);

	/* Put data onto gpios */
	gpio_put_masked(ADDR_LOW_PINS, value << A0);

	/* Set address low pins as output */
	gpio_set_dir_masked(ADDR_LOW_PINS, ADDR_LOW_PINS);

	/* Drive clock pin high, wait a little and drive back low */
	sleep_us(1);
	gpio_put(BUFFER_CLK, 1);
	sleep_us(1);
	gpio_put(BUFFER_CLK, 0);
}

/* Prepare pico, buffer and memory to work */
void flash_prepare_programmer(void) {

	/* Initialize gpios */
	flash_gpio_init();

	/* Write zero to address low buffer */
	flash_write_buffer(0);
}

/* Outputs address onto address pins and drives appropriate CE control pin
 * low depending on given address
 *
 *  REMEMBER TO DISABLE ADDRESS AFTER USAGE
 *
 *  Returns nothing.
 *
 *  Argument:
 *  address	: Address to be enabled
 */
void flash_enable_address(uint32_t address) {

	uint which = ((address & 0x1) ^ ENDIAN) ? CE_HIGH : CE_LOW;
	address >>= 1;

	/* Set address low part */
	flash_write_buffer(address & 0xFF);

	/* Set address high part */
	gpio_put_masked(ADDR_HIGH_PINS, (address >> 8) << A8);

	/* Set CE pin low */
	//sleep_us(1);
	gpio_put(which, 0);

	/* Turn on LED to indicate CE is low */
	gpio_put(LED, 1);
}

/* Disables memory by driving CE pins high */
void flash_disable_address(void) {

	gpio_put_masked(CE_HIGH_PIN | CE_LOW_PIN,
		CE_HIGH_PIN | CE_LOW_PIN);

	/* Turn off LED to indicate CE is back high */
	gpio_put(LED, 0);
}

/* Put address and data byte onto pins and set WE to low for a period of
 * time.
 * This does not program any byte. It's used for commands.
 *
 * Returns nothing.
 *
 * Arguments:
 * address	: Address to be put onto address pins
 * byte		: Byte to be put onto data pins
 */
void flash_put_byte(uint32_t address, char byte) {

	/* Output address and enable memory */
	flash_enable_address(address);

	/* Set data direction as output and put data */
	gpio_set_dir_masked(DATA_PINS, DATA_PINS);
	gpio_put_masked(DATA_PINS, ((int)byte) << D0);

	/* Enable memory input (write data) */
	gpio_put(WE, 0);
	sleep_us(SLEEP_TIME_US);
	gpio_put(WE, 1);

	/* Set data direstion as input to prevent any shorts if present */
	gpio_set_dir_masked(DATA_PINS, 0);

	flash_disable_address();
	sleep_us(SLEEP_TIME_US);
}

/* Erase whole chip
 Erasing prepares memory for writing*/
void flash_chip_erase(void) {

	/* Perform Chip-Erase command */
	/* Erase low memory */
	flash_put_byte((0x5555 << 1) | 0x0, 0xAA);
	flash_put_byte((0x2AAA << 1) | 0x0, 0x55);
	flash_put_byte((0x5555 << 1) | 0x0, 0x80);
	flash_put_byte((0x5555 << 1) | 0x0, 0xAA);
	flash_put_byte((0x2AAA << 1) | 0x0, 0x55);
	flash_put_byte((0x5555 << 1) | 0x0, 0x10);

	/* Erase high memory */
	flash_put_byte((0x5555 << 1) | 0x1, 0xAA);
	flash_put_byte((0x2AAA << 1) | 0x1, 0x55);
	flash_put_byte((0x5555 << 1) | 0x1, 0x80);
	flash_put_byte((0x5555 << 1) | 0x1, 0xAA);
	flash_put_byte((0x2AAA << 1) | 0x1, 0x55);
	flash_put_byte((0x5555 << 1) | 0x1, 0x10);

	/* Sleep 100ms for command to finish internally */
	sleep_ms(100);
}

/* Write byte to memory at given address
 *
 * Returns nothing.
 *
 * Arguments:
 * address	: Addresss where data is to be saved
 * byte		: Data to be saved
 */
void flash_write_byte(uint32_t address, char byte) {

	int which = address & 0x1;
	/* Perform Byte-Program command */
	flash_put_byte((0x5555 << 1) | which, 0xAA);
	flash_put_byte((0x2AAA << 1) | which, 0x55);
	flash_put_byte((0x5555 << 1) | which, 0xA0);
	flash_put_byte(address, byte); /* Write byte itself at given address */

	/* Sleep 20µs for command to finish internally */
	sleep_us(20);
}

/* Read byte from memory at given address
 *
 * Returns read character.
 *
 * Arguemnt:
 * address	: Addresss from which data is read
 */
char flash_read_byte(uint32_t address) {

	char result = 0;

	/* Output address and enable memory */
	flash_enable_address(address);

	/* Set data direction as input */
	gpio_set_dir_masked(DATA_PINS, 0);

	/* Enable memory output (set OE to low) */
	gpio_put(OE, 0);

	/* Read result */
	sleep_us(SLEEP_TIME_US);
	result = (gpio_get_all() & DATA_PINS) >> D0;

	/* Disable memory (set OE and CE to high) */
	gpio_put(OE, 1);
	flash_disable_address();
	sleep_us(SLEEP_TIME_US);

	return result;
}

/* Read range of memory and display in hexdump style
 *
 * Returns nothing.
 *
 * Arguemnts:
 * start	: Starting address
 * end		: Ending address
 */
void flash_read_memory(int start, int end) {

	char byte;
	int display_start = start & 0xfffffff0;
	int display_end = (end & 0xfffffff0) + 0x10;

	for(int i = display_start; i < display_end; i++) {

		if(!(i & 0x0f))
			printf("\n%05X:", i);

		if(start > i || i > end)
			printf("  .");
		else {
			byte = flash_read_byte(i);
			printf(" %02X", byte);
		}
	}

	printf("\n\n");
}

int main() {

	int led_state = 0;
	int n, m;
	uint32_t prev_time, time;
	char command;
	char endian = 0;
	char input_buffer[INPUT_BUFFER_SIZE];
	char* endptr;
	
	/* Initialize board and memory */
	stdio_init_all();
	stdio_usb_init();
	flash_prepare_programmer();

	/* Wait a little for initialization */
	sleep_ms(2000);

	printf("\n16-bit Flash programmer v0.2\nPawel Szymanski 06.2025"
		" - rev. 10.2025\n");
	stdio_flush();

	while(1) {
		/* Print info */
		printf("Enter command or 'h' to print help page:\n\n");
		stdio_flush();

		/* Scan for input */
		scanf("%s", input_buffer);
		command = to_lower(*input_buffer);
		printf("\n");

		/* Execute command */
		switch(command) {
			case 'h': /* print help */
				print_help();
			break;
			case 'r': { /* read memory contents */
				/* Convert strings into ints */
				n = hexstr2int(input_buffer + 2, &endptr);
				m = hexstr2int(endptr + 1, 0);

				/* Validate n and m */
				if(n > m || n > MEMORY_ADDRESS_SPACE || m > MEMORY_ADDRESS_SPACE) {
					printf("Invalid memory address\n");
					break;
				}

				flash_read_memory(n, m);
			} break;
			case 'f': { /* write file to memory */
				/* Hang and wait for first character */
				m = getchar();

				/* Erase memory and prepare for writing */
				flash_chip_erase();
				n = 0;
				prev_time = time_us_32();

				flash_write_byte(n++, m); /* Write first read byte */
				/* Read data from USB and write to memory */
				while(2137) {
					m = getchar();
					/* Monitor time between byte writes */
					time = time_us_32();
					if(time - prev_time > 1000) {
						break;
					}
					prev_time = time;
					/* Write byte to memory */
					//printf(" %x", m);
					flash_write_byte(n++, m);
				}

				printf("Successfully written new program to memory.\n");
			} break;
			case 'e': { /* Erase memory */
				flash_chip_erase();
			} break;
			case 's': {
				printf("Shutting down...\n");
				sleep_ms(500);
				return 0;
			} break;
			case 'm': {
				/* Invert endianess */
				ENDIAN = 1 - ENDIAN;
				printf("Changed endianness to: %s\n", ENDIAN ? "big" : "little");
			} break;
			default: /* unknown command */
				printf("Unknown command '%c'\n", command);
		}
	}

	return 0;
}
