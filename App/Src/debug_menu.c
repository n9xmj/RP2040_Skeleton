/******************************************************************************
 * debug_menu.c
 *
 * Bare-bones console debug menu built on the menusystem framework.
 *
 * Skeleton content only: help, status, a logging test and a menusystem demo.
 * Build the menu up by adding menu_item_t entries to x_debug_top_menu (and
 * sub-menus) and pointing them at your own command handlers.
 ******************************************************************************/

/*============================================================================
 * INCLUDES
 *==========================================================================*/

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

#include "hardware/watchdog.h"

#include "device_config.h"
#include "menusystem.h"
#include "app_main.h"
#include "blink.h"
#include "nvm_list.h"
#include "params.h"
#include "debug_menu.h"
#include "stdio_retarget.h"
#include "uart_stream.h"
#include "utils.h"
#include "automation_console.h"

/*============================================================================
 * PRIVATE PROTOTYPES
 *==========================================================================*/

static void v_debug_software_reset(void);
static void v_debug_status(void);
static void v_debug_quick_test_1(void);
static void v_debug_quick_test_2(void);
static void v_debug_menu_exec(char c_key);

/*============================================================================
 * PRIVATE FUNCTIONS (menu command handlers)
 *==========================================================================*/

/* Resets the whole chip except its oscillators, through the watchdog. That stops
 * DMA too, which a reset of the processor alone would not. */
static void v_debug_software_reset(void)
{
    (void) x_nvm_commit(&g_x_nvm_param);        /* save changes still waiting */
    printf("Resetting...\r\n");
    v_uart_stream_tx_flush(h_stdio_retarget_get_stream());      /* until the last bit is out */
    watchdog_reboot(0, 0, 0);
    while (true)
    {
        tight_loop_contents();
    }
}

static void v_debug_status(void)
{
    uart_stream_h_t h_stream = h_stdio_retarget_get_stream();

    printf("Up %lu ms, %lu periodic ticks, %lu jobs run\r\n"
           "Console %lu baud, %lu interrupts, %lu errors\r\n",
           (unsigned long) SYSTEM_TICK(),
           (unsigned long) g_u32_periodic_ticks,
           (unsigned long) g_u32_jobs_run,
           (unsigned long) u32_uart_stream_get_baud(h_stream),
           (unsigned long) u32_uart_stream_get_isr_service_count(h_stream),
           (unsigned long) u32_uart_stream_get_error_count(h_stream));
}

static void v_debug_quick_test_1(void)
{
    // Logging API integration test.
    // Exercises every macro form in log_helpers.h against the vendored module
    // in App/logging/, and confirms the application-supplied timestamp bridge
    // (u32_log_timestamp_ms in logging_port.c) is the one being called -- a
    // weak-default fallback would show (0.000) on every line.

    printf("\r\n--- logging API test ---\r\n");

    // Timestamped + [TAG] forms. LOGCT takes its color from the tag.
    LOGCT(LOG_SYSTEM, "LOGCT: tag color, value = %d", 42);
    LOG(LOG_SYSTEM, "LOG: no color, string = %s", "abc");
    LOGC(LOG_SYSTEM, LOGC_WARNING, "LOGC: explicit color (warning)");
    LOGC(LOG_SYSTEM, LOGC_ERROR, "LOGC: explicit color (error)");

    // Plain forms: no timestamp, no [TAG] prefix.
    LOG_PLAIN(LOG_SYSTEM, "LOG_PLAIN: bare text, no prefix\r\n");
    LOGC_PLAIN(LOG_SYSTEM, LOGC_CYAN, "LOGC_PLAIN: colored, no prefix");
    LOGCT_PLAIN(LOG_SYSTEM, "LOGCT_PLAIN: tag color, no prefix");

    // Build-gated forms.
    DPRINTF("DPRINTF: DEBUG-build only, no newline added\r\n");
    DPRINTF_TS("DPRINTF_TS: DEBUG-build only, timestamped");
    RPRINTF("RPRINTF: unconditional, survives a release build\r\n");

    // A class set to LOG_LEVEL_QUIET compiles out entirely -- this line should
    // produce no output at all.
    LOGCT(LOG_JOBS, "LOG_JOBS is QUIET; you should NOT see this");

    // Verbosity ladder. Every value below is a compile-time constant, so these
    // are the decisions the compiler actually made, not a runtime re-check.
    printf("\r\n  LOG_LEVEL = %d (0=QUIET 1=ALWAYS 2=ERROR 3=WARNING 4=INFO 5=DEBUG)\r\n",
           LOG_LEVEL);
    printf("  %-12s tier %d  emit=%d\r\n", LOG_SYSTEM_TAG, LOG_SYSTEM, LOG_EMIT(LOG_SYSTEM));
    printf("  %-12s tier %d  emit=%d\r\n", LOG_JOBS_TAG,   LOG_JOBS,   LOG_EMIT(LOG_JOBS));

    // The two edges that the ladder ordering exists to get right. Both are
    // evaluated by the preprocessor here exactly as they are inside a LOGxx().
    printf("  a QUIET class under a DEBUG ceiling  -> emit=%d (want 0)\r\n",
           (LOG_LEVEL_QUIET != LOG_LEVEL_QUIET && LOG_LEVEL_QUIET <= LOG_LEVEL_DEBUG));
    printf("  an ALWAYS class under a QUIET ceiling -> emit=%d (want 0)\r\n",
           (LOG_LEVEL_ALWAYS != LOG_LEVEL_QUIET && LOG_LEVEL_ALWAYS <= LOG_LEVEL_QUIET));
    printf("  an ERROR class under a WARNING ceiling-> emit=%d (want 1)\r\n",
           (LOG_LEVEL_ERROR != LOG_LEVEL_QUIET && LOG_LEVEL_ERROR <= LOG_LEVEL_WARNING));
    printf("  a DEBUG class under a WARNING ceiling -> emit=%d (want 0)\r\n",
           (LOG_LEVEL_DEBUG != LOG_LEVEL_QUIET && LOG_LEVEL_DEBUG <= LOG_LEVEL_WARNING));

    // Single-statement behaviour: with the do{}while(0) wrapper this compiles
    // and takes the else. A bare braced macro body would not compile at all.
    if (LOG_SYSTEM == LOG_LEVEL_QUIET)
        LOGCT(LOG_SYSTEM, "dangling-else check: taken the wrong way");
    else
        printf("  dangling-else check: compiled and took the else\r\n");


    // Two timestamps a known interval apart. The delta proves the tick is
    // real and advancing rather than a stuck constant.
    LOGCT(LOG_SYSTEM, "timestamp check: t0");
    sleep_ms(250);
    LOGCT(LOG_SYSTEM, "timestamp check: t0 + 250 mS");

    printf("--- end logging API test ---\r\n");
}

static void v_debug_quick_test_2(void)
{
    printf("Quick test function 2 (stub)\r\n");
}

#if ACON_ENABLED
/*
 * Human-driven entry to the automation console. The machine (SCRIPT-mode) entry
 * is the 0xDA sentinel intercepted in v_debug_menu_service() below.
 */
static void v_debug_automation_console(void)
{
    printf("Automation console - Ctrl-C or 'Q' to return, 'L' lists ops\r\n");
    v_automation_console_run(ACON_MODE_HUMAN);
    printf("\r\nReturned from automation console\r\n");
}
#endif

/*============================================================================
 * MENU DEFINITION
 *==========================================================================*/

/* ---------------------------------------------------------------------------
 * DEMO: menusystem KEY_LIST_FUNCTION + HELP_TEXT_VARIABLE worked example
 * (documented in App/menusystem/README.md). Presented as a self-contained
 * submenu reached from the main menu, so it lifts out cleanly when this skeleton
 * is cloned for a real project: delete this block, the x_keylist_demo_menu array
 * below, and the one CALL_MENU entry in x_debug_top_menu that points at it.
 * ------------------------------------------------------------------------- */
static uint32_t u32_test_values[4];

/* HELP_TEXT_VARIABLE emitter: redraws the live values (and their keys) on every
 * menu print, giving the KEY_LIST entry -- which prints nothing itself -- a
 * legend and a readout in one. */
static void v_test_values_help(void)
{
    uint8_t u8_i;

    for (u8_i = 0; u8_i < 4; u8_i++)
    {
        printf("[%c] Edit test value %u = %lu\r\n",
               "1234"[u8_i], (unsigned) (u8_i + 1),
               (unsigned long) u32_test_values[u8_i]);
    }
}

/* KEY_LIST_FUNCTION handler: keys '1'..'4' all land here. The framework passes
 * the matched key's index in the "1234" list, so u8_index is already the array
 * index -- no lookup needed.
 *
 * Numeric-entry convention (reader is i_getline() in utils.c): a blank line or
 * ESC leaves the setting unchanged; strtoul base 0 accepts decimal, 0x-hex and
 * 0-octal; anything non-numeric, with trailing junk, or out of range prints
 * "Invalid value" and re-prompts. (Ctrl-X line-clear is handled inside
 * i_getline, so the caller never sees it.) */
static void v_edit_test_value(char c_key, uint8_t u8_index)
{
    char str_line[16];

    (void) c_key;

    for (;;)
    {
        char *pc_end;
        unsigned long ul_val;

        printf("Test value %u [now %lu]: ",
               (unsigned) (u8_index + 1), (unsigned long) u32_test_values[u8_index]);

        if (i_getline(str_line, (uint16_t) (sizeof(str_line) - 1u)) <= 0)
        {
            return;                     /* ESC (-1) or blank line (0): unchanged */
        }

        errno = 0;
        ul_val = strtoul(str_line, &pc_end, 0);     /* 0x.. hex, 0.. octal, else decimal */
        if ((*pc_end == '\0') && (errno == 0))      /* whole line parsed, no overflow */
        {
            u32_test_values[u8_index] = (uint32_t) ul_val;
            return;                     /* accepted */
        }

        printf("Invalid value\r\n");    /* re-prompt */
    }
}

static const menu_item_t x_keylist_demo_menu[] =
{
    {   /* live values -- redrawn on every print; doubles as the KEY_LIST legend */
        .x_type                 = MENU_ITEM_HELP_TEXT_VARIABLE,
        .c_key                  = 0,
        .p_c_text               = "\r\n--- KEY_LIST_FUNCTION demo ---\r\n",
        .pfn_help_text_function = v_test_values_help
    },
    {
        .x_type = MENU_ITEM_HELP,
        .c_key = '?',
        .p_c_text = NULL
    },
    {
        .x_type = MENU_ITEM_HELP_HIDDEN,
        .c_key = '\r',
        .p_c_text = NULL
    },
    {   /* keys '1'..'4' -> one handler, indexed by list position */
        .x_type                = MENU_ITEM_KEY_LIST_FUNCTION,
        .p_c_key_list          = "1234",
        .pfn_key_list_function = v_edit_test_value
    },
    {
        .x_type = MENU_ITEM_RETURN_TO_PREVIOUS_MENU,
        .c_key = '\x1B',
        .p_c_text = "Return to previous menu"
    },
    {
        .x_type = MENU_ITEM_END_OF_LIST,
    }
};

/* ---------------------------------------------------------------------------
 * LED blink demo (see blink.h)
 * ------------------------------------------------------------------------- */
static void v_blink_help(void)
{
    uint32_t u32_ms = u32_blink_get_interval();

    if (u32_ms == 0U)
    {
        printf("Off\r\n");
    }
    else
    {
        printf("Toggling every %lu ms\r\n", (unsigned long) u32_ms);
    }
}

/* '+' or '=' faster, '-' slower, '0' off. From off, all but '0' start at the
 * default. */
static void v_blink_key(char c_key)
{
    uint32_t u32_ms = u32_blink_get_interval();

    if (c_key == '0')
    {
        u32_ms = 0U;
    }
    else if (u32_ms == 0U)
    {
        u32_ms = BLINK_INTERVAL_DEFAULT_MS;
    }
    else if ((c_key == '+') || (c_key == '='))
    {
        u32_ms = (u32_ms > 1U) ? (u32_ms / 2U) : 1U;
    }
    else
    {
        u32_ms = (u32_ms < (BLINK_INTERVAL_MAX_MS / 2U)) ? (u32_ms * 2U) : BLINK_INTERVAL_MAX_MS;
    }
    (void) b_blink_set_interval(u32_ms);
    v_blink_help();
}

static void v_blink_enter_interval(void)
{
    char str_line[12];

    for (;;)
    {
        char *pc_end;
        unsigned long ul_ms;

        printf("Interval in ms, 0 to %u (0 = off): ", (unsigned) BLINK_INTERVAL_MAX_MS);
        if (i_getline(str_line, (uint16_t) (sizeof(str_line) - 1u)) <= 0)
        {
            break;                      /* ESC or blank line: unchanged */
        }

        errno = 0;
        ul_ms = strtoul(str_line, &pc_end, 0);
        if ((*pc_end == '\0') && (errno == 0) && b_blink_set_interval(ul_ms))
        {
            break;
        }
        printf("Invalid value\r\n");
    }
    v_blink_help();
}

static const menu_item_t x_blink_menu[] =
{
    {
        .x_type                 = MENU_ITEM_HELP_TEXT_VARIABLE,
        .c_key                  = 0,
        .p_c_text               = "\r\n--- LED blink demo ---\r\n",
        .pfn_help_text_function = v_blink_help
    },
    {
        .x_type = MENU_ITEM_HELP,
        .c_key = '?',
        .p_c_text = NULL
    },
    {
        .x_type = MENU_ITEM_HELP_HIDDEN,
        .c_key = '\r',
        .p_c_text = NULL
    },
    {
        .x_type = MENU_ITEM_KEY_FUNCTION,
        .c_key = '+',
        .p_c_text = "or [=] Faster",
        .pfn_key_function = v_blink_key
    },
    {
        /* Hidden: with no text, an entry works but is not listed. This is '+'
         * without the Shift key; the entry above mentions it. */
        .x_type = MENU_ITEM_KEY_FUNCTION,
        .c_key = '=',
        .p_c_text = NULL,
        .pfn_key_function = v_blink_key
    },
    {
        .x_type = MENU_ITEM_KEY_FUNCTION,
        .c_key = '-',
        .p_c_text = "Slower",
        .pfn_key_function = v_blink_key
    },
    {
        .x_type = MENU_ITEM_KEY_FUNCTION,
        .c_key = '0',
        .p_c_text = "Off",
        .pfn_key_function = v_blink_key
    },
    {
        .x_type = MENU_ITEM_FUNCTION,
        .c_key = 'i',
        .p_c_text = "Enter an interval",
        .pfn_function = v_blink_enter_interval
    },
    {
        .x_type = MENU_ITEM_RETURN_TO_PREVIOUS_MENU,
        .c_key = '\x1B',
        .p_c_text = "Return to previous menu"
    },
    {
        .x_type = MENU_ITEM_END_OF_LIST,
    }
};

/* ---------------------------------------------------------------------------
 * Settings in flash (see params.h)
 * ------------------------------------------------------------------------- */
static void v_nvm_help(void)
{
    printf("Test parameter 1 = 0x%lX%s\r\n", (unsigned long) g_u32_test_param_1,
           g_x_nvm_param.u8_need_commit ? " (not saved yet)" : "");
}

static void v_nvm_list(void)
{
    if (x_nvm_list(&g_x_nvm_param) != NVM_ERROR_NONE)
    {
        printf("Settings are not available\r\n");
        return;
    }
    printf("Live copy %u; at start-up %u good, %u repaired\r\n",
           g_x_nvm_param.u8_live_block, g_x_nvm_param.u8_valid_blocks,
           g_x_nvm_param.u8_repaired_blocks);
}

static void v_nvm_set_test_param(void)
{
    char str_line[12];

    for (;;)
    {
        char *pc_end;
        unsigned long ul_value;

        printf("Test parameter 1 (0x for hex): ");
        if (i_getline(str_line, (uint16_t) (sizeof(str_line) - 1u)) <= 0)
        {
            break;                      /* ESC or blank line: unchanged */
        }

        errno = 0;
        ul_value = strtoul(str_line, &pc_end, 0);
        if ((*pc_end == '\0') && (errno == 0))
        {
            g_u32_test_param_1 = ul_value;
            (void) x_nvm_set(&g_x_nvm_param, NVM_PARAM_TEST_1, &g_u32_test_param_1);
            break;
        }
        printf("Invalid value\r\n");
    }
    v_nvm_help();
}

static void v_nvm_save(void)
{
    nvm_error_t x_status = x_nvm_commit(&g_x_nvm_param);

    if (x_status == NVM_ERROR_NONE)
    {
        printf("Saved\r\n");
    }
    else if (x_status == NVM_ERROR_NO_CHANGE)
    {
        printf("Nothing to save\r\n");
    }
    else
    {
        printf("Save failed, status %d\r\n", (int) x_status);
    }
}

static const menu_item_t x_nvm_menu[] =
{
    {
        .x_type                 = MENU_ITEM_HELP_TEXT_VARIABLE,
        .c_key                  = 0,
        .p_c_text               = "\r\n--- NVM parameters ---\r\n",
        .pfn_help_text_function = v_nvm_help
    },
    {
        .x_type = MENU_ITEM_HELP,
        .c_key = '?',
        .p_c_text = NULL
    },
    {
        .x_type = MENU_ITEM_HELP_HIDDEN,
        .c_key = '\r',
        .p_c_text = NULL
    },
    {
        .x_type = MENU_ITEM_FUNCTION,
        .c_key = 'l',
        .p_c_text = "List everything stored",
        .pfn_function = v_nvm_list
    },
    {
        .x_type = MENU_ITEM_FUNCTION,
        .c_key = 't',
        .p_c_text = "Set test parameter 1",
        .pfn_function = v_nvm_set_test_param
    },
    {
        .x_type = MENU_ITEM_FUNCTION,
        .c_key = 'w',
        .p_c_text = "Save now (otherwise 5 s after the last change)",
        .pfn_function = v_nvm_save
    },
    {
        .x_type = MENU_ITEM_RETURN_TO_PREVIOUS_MENU,
        .c_key = '\x1B',
        .p_c_text = "Return to previous menu"
    },
    {
        .x_type = MENU_ITEM_END_OF_LIST,
    }
};

static const menu_item_t x_debug_top_menu[] =
{
    {
        .x_type = MENU_ITEM_HELP_TEXT_FIXED,
        .c_key = 0,
        .p_c_text = "\r\n--- " PRODUCT_NAME " v" FIRMWARE_VERSION " Main Menu ---\r\n"
    },
    {
        .x_type = MENU_ITEM_HELP,
        .c_key = '?',
        .p_c_text = NULL
    },
    {
        .x_type = MENU_ITEM_FUNCTION,
        .c_key = '!',
        .p_c_text = "Software reset",
        .pfn_function = v_debug_software_reset
    },
    {
        .x_type = MENU_ITEM_FUNCTION,
        .c_key = '#',
        .p_c_text = "Print startup banner",
        .pfn_function = v_print_startup_banner
    },
    {
        /* Bare <Enter> re-prints the menu without logging an unknown key. */
        .x_type = MENU_ITEM_HELP_HIDDEN,
        .c_key = '\r',
        .p_c_text = NULL
    },
    {
        .x_type = MENU_ITEM_FUNCTION,
        .c_key = 's',
        .p_c_text = "Status",
        .pfn_function = v_debug_status
    },
    {
        .x_type = MENU_ITEM_FUNCTION,
        .c_key = 'q',
        .p_c_text = "Quick test function 1",
        .pfn_function = v_debug_quick_test_1
    },
    {
        .x_type = MENU_ITEM_FUNCTION,
        .c_key = 'Q',
        .p_c_text = "Quick test function 2",
        .pfn_function = v_debug_quick_test_2
    },
    {
        .x_type   = MENU_ITEM_CALL_MENU,
        .c_key    = 'b',
        .p_c_text = "LED blink demo",
        .p_x_menu = x_blink_menu
    },
    {
        .x_type   = MENU_ITEM_CALL_MENU,
        .c_key    = 'n',
        .p_c_text = "NVM parameters",
        .p_x_menu = x_nvm_menu
    },
#if ACON_ENABLED
    {
        .x_type = MENU_ITEM_FUNCTION,
        .c_key = 'a',
        .p_c_text = "Automation console (human-driven)",
        .pfn_function = v_debug_automation_console
    },
#endif
    {   /* DEMO: self-contained menusystem example -- see block above / README */
        .x_type   = MENU_ITEM_CALL_MENU,
        .c_key    = 'k',
        .p_c_text = "menusystem KEY_LIST demo",
        .p_x_menu = x_keylist_demo_menu
    },
    {
        /* Hidden: ESC at the top level has nowhere to pop. menusystem replies
         * "[At top-level menu]" on an empty-stack return, so a spammed ESC
         * confirms you are fully backed out -- no custom function needed. */
        .x_type = MENU_ITEM_RETURN_TO_PREVIOUS_MENU,
        .c_key = '\x1B',
        .p_c_text = NULL
    },
    {
        .x_type = MENU_ITEM_END_OF_LIST,
    }
};

/*============================================================================
 * MENU CONTROL + SERVICE
 *==========================================================================*/

static void *x_debug_menu_stack[4];
static menu_control_t x_debug_menu_control;
#define DEBUG_MENU_STACK_DEPTH  (sizeof(x_debug_menu_stack) / sizeof(void *))

void v_debug_menu_init(void)
{
    v_menu_init(&x_debug_menu_control,
                x_debug_top_menu,
                &x_debug_menu_stack[0],
                DEBUG_MENU_STACK_DEPTH);

    /* key == 0xFF requests the initial help printout. */
    v_menu_exec(&x_debug_menu_control, 0xFF);
}

static void v_debug_menu_exec(char c_key)
{
    if (x_debug_menu_control.pap_x_menu == NULL)
    {
        v_debug_menu_init();
    }
    v_menu_exec(&x_debug_menu_control, c_key);
}

void v_debug_menu_service(void)
{
    static uint8_t u8_reentry_lock;
    int i_key;
    char str_key[4];

    if (u8_reentry_lock)
    {
        return;
    }
    u8_reentry_lock = 1;

    do
    {
        i_key = i_getchar_nonblocking();    /* the SDK's getchar() would wait */
        if (i_key < 0)
        {
            break;              /* no input pending */
        }

#if ACON_ENABLED
        /* Automation-console SCRIPT entry: a machine sends the non-typeable 0xDA
         * sentinel. Intercepted before the echo so it never reaches the menu
         * dispatcher. Runs with u8_reentry_lock held, which stops the nested
         * v_debug_menu_service() (reached via v_app_polling_task) from stealing
         * the console's input. */
        if ((uint8_t) i_key == ACON_ENTER)
        {
            v_automation_console_run(ACON_MODE_SCRIPT);
            continue;
        }
#endif

        /* A serial port being opened or closed can put a glitch on the line,
         * which arrives as something like 0xC0. menusystem looks at 7 bits only
         * and would take that for '@'. */
        if (i_key >= 0x80)
        {
            continue;
        }

        pc_char_to_str((char) i_key, str_key);
        printf("Cmd [%s]\r\n", str_key);
        v_debug_menu_exec((char) i_key);
    }
    while (1);

    u8_reentry_lock = 0;
}
