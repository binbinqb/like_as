/**
 * @file    main.c
 * @brief   Minimal entry point for the cvm0146_evb_cmake validation project.
 *
 * @details This firmware is a vertical slice for validating the Kconfig +
 *          CMake + Ninja toolchain. It binds the shell to the platform
 *          console, then pumps sh_task() in a tight loop.
 *          Product features are intentionally excluded; see cvm0146_evb
 *          for the full application.
 *
 * @author  binbina
 * @version V1.0.0
 */

#include "platform.h"
#include "sh.h"

static int shell_getc(void)
{
	return Platform_GetChar();
}

static void shell_write(const uint8_t *data, uint16_t len)
{
	uint16_t i;

	for (i = 0u; i < len; i++)
	{
		Platform_PutChar((char)data[i]);
	}
}

static uint32_t shell_ms(void)
{
	return Platform_NowMs();
}

static const sh_io_t s_shellIo = {
	.getc = shell_getc,
	.write = shell_write,
	.ms = shell_ms,
};

int main(void)
{
	Platform_Init();
	Platform_InitTick();

	(void)sh_bind_io(&s_shellIo);
	sh_init();
	sh_banner();

	for (;;)
	{
		sh_task();
	}

	return 0;
}
