// SPDX-License-Identifier: MIT
// Copyright (c) 2026 fruit-bat
#include <stdio.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/gpio.h"
#include "PicoCoreVoltage.h"
#include "hardware/structs/bus_ctrl.h"
#include "hardware/dma.h"
#include "hardware/uart.h"
#include "pico/sem.h"
#include "hardware/pwm.h"
#include "hid_app.h"

#if defined(USE_PS2_KBD)
#include "ps2kbd.h"
#endif

#ifdef USE_KEY_MATRIX
#include "ZxSpectrumKeyMatrix.h"
#include "ZxSpectrumMatrixJoystick.h"
#endif

extern "C" {
#include "dvi.h"
#include "dvi_serialiser.h"
#ifdef DVI_CUSTOM_CONFIG
#include "custom_dvi_pin_configs.h"
#else
#include "common_dvi_pin_configs.h"
#endif
#include "tmds_encode_zxspectrum.h"
}
#include "ZxSpectrumFatSpiKiosk.h"
#include "ZxSpectrum.h"
#include "ZxSpectrumHidKeyboard.h"
#include "ZxSpectrumDualJoystick.h"
#include "ZxSpectrumHidJoystick.h"
#include "ZxSpectrumHidMouse.h"
#include "ZxSpectrumNespadJoystick.h"
#ifdef ZX_PAD_MAP
#include "ZxSpectrumPadJoystick.h"
#endif
#if CFG_TUH_RPI_PIO_USB
#include "pio_usb.h"
#include "pio_usb_frame.h"
#endif
#ifdef ZX_BOOTLOADER
#include "hardware/structs/qmi.h"
#endif

#include "bsp/board.h"
#include "tusb.h"
#include <pico/printf.h>
#include "SdCardFatFsSpi.h"
#include "QuickSave.h"
#include "PicoWinHidKeyboard.h"
#include "PicoDisplay.h"
#include "PicoCharRenderer.h"
#include "ZxSpectrumMenu.h"
#include "ZxSpectrumFileSettings.h"
#include "ZxSpectrumAudioDriver.h"
#include "ZxSpectrumVideoDriver.h"
#ifdef ZX_PANEL
#include "ZxPanelRenderLoop.h"
#endif

#define UART_ID uart0
#define BAUD_RATE 115200

// We are using pins 0 and 1, but see the GPIO function select table in the
// datasheet for information on which other pins can be used.
#define UART_TX_PIN 0
#define UART_RX_PIN 1

// DVDD 1.2V (1.1V seems ok too)
#define VREG_VSEL VREG_VOLTAGE_1_20

#define LED_PIN 25

static SdCardFatFsSpi sdCard0(0);

// ZX Spectrum emulator
static ZxSpectrumFatSpiKiosk zxSpectrumKisok(
  &sdCard0,
  "zxspectrum"
); 
static ZxSpectrumFileLoop snapFileLoop; 
static QuickSave quickSave;
static ZxSpectrumHidMouse mouse;
static ZxSpectrumNespadJoystick joystickNespad;
#ifdef NESPAD_ENABLE
static ZxSpectrumHidJoystick joystickHid;
static ZxSpectrumDualJoystick joystick(&joystickHid, &joystickNespad);
#elif defined(USE_KEY_MATRIX)
static ZxSpectrumHidJoystick joystickHid;
static ZxSpectrumMatrixJoystick joystickMatrix;
static ZxSpectrumDualJoystick joystick(
  &joystickHid, 
  &joystickMatrix
);
#elif defined(ZX_PAD_MAP)
static ZxPadMap padMap;
static ZxSpectrumPadJoystick joystick(&padMap);
#else
static ZxSpectrumHidJoystick joystick;
#endif
static ZxSpectrumHidKeyboard keyboard1(
  &snapFileLoop,
  &quickSave,
  &joystick,
  &mouse
);
static ZxSpectrumHidKeyboard keyboard2(
  &snapFileLoop, 
  &quickSave, 
  0,
  0
);
static ZxSpectrum zxSpectrum(
  &keyboard1, 
  &keyboard2,  
  &joystick,
  &mouse
);
static ZxSpectrumFileSettings zxSpectrumSettings(
  &sdCard0,
  "zxspectrum", ".config"
);
static ZxSpectrumMenu picoRootWin(
  &sdCard0,
  &zxSpectrum,
  &zxSpectrumSettings
);
static PicoDisplay picoDisplay(
  pcw_screen(),
  &picoRootWin
);
static PicoWinHidKeyboard picoWinHidKeyboard(
  &picoDisplay
);

static bool showMenu = true;
static volatile bool toggleMenu = false;

extern "C" void __not_in_flash_func(process_mouse_report)(hid_mouse_report_t const * report)
{
  // static hid_mouse_report_t prev_report = { 0 };

  // //------------- button state  -------------//
  // uint8_t button_changed_mask = report->buttons ^ prev_report.buttons;
  // if ( button_changed_mask & report->buttons)
  // {
  //   printf(" %c%c%c ",
  //      report->buttons & MOUSE_BUTTON_LEFT   ? 'L' : '-',
  //      report->buttons & MOUSE_BUTTON_MIDDLE ? 'M' : '-',
  //      report->buttons & MOUSE_BUTTON_RIGHT  ? 'R' : '-');
  // }

  //------------- cursor movement -------------//
  // printf("(%d %d %d %d)\r\n", report->x, report->y, report->wheel, report->pan);

  mouse.xDelta(report->x);
  mouse.yDelta(report->y);
  mouse.wDelta(report->wheel);
  mouse.setButtons(report->buttons);
}

extern "C"  void __not_in_flash_func(process_mouse_mount)(uint8_t dev_addr, uint8_t instance) {
//  printf("Mouse connected %d %d\n", dev_addr, instance);
  mouse.mount();
}

extern "C"  void __not_in_flash_func(process_mouse_unmount)(uint8_t dev_addr, uint8_t instance) {
//  printf("Mouse disonnected %d %d\n", dev_addr, instance);
  mouse.unmount();
}

void print(hid_keyboard_report_t const *report) {
	printf("HID key report modifiers %2.2X report ", report->modifier);
	for(int i = 0; i < 6; ++i) printf("%2.2X", report->keycode[i]);
	printf("\n");
}

extern "C"  void __not_in_flash_func(process_kbd_mount)(uint8_t dev_addr, uint8_t instance) {
  keyboard1.mount();
}

extern "C"  void __not_in_flash_func(process_kbd_unmount)(uint8_t dev_addr, uint8_t instance) {
  keyboard1.unmount();
}

extern "C"  void __not_in_flash_func(process_kbd_report)(hid_keyboard_report_t const *report, hid_keyboard_report_t const *prev_report) {
#if 0
  // Some help debugging keyboard input/drivers
	printf("PREV ");print(prev_report);
	printf("CURR ");print(report);
#endif

  int r;
  if (showMenu) {
    r = picoWinHidKeyboard.processHidReport(report, prev_report);
  }
  else {
    r = keyboard1.processHidReport(report, prev_report);
  }
  if (r) {
    toggleMenu = true;
    picoRootWin.repaint();
    picoWinHidKeyboard.cancelRepeat();
  }
}

void __not_in_flash_func(process_picomputer_kbd_report)(hid_keyboard_report_t const *report, hid_keyboard_report_t const *prev_report) {
  int r;
  if (showMenu) {
    r = picoWinHidKeyboard.processHidReport(report, prev_report);
  }
  else {
    r = keyboard2.processHidReport(report, prev_report);
  }
  if (r) {
    toggleMenu = true;
    picoRootWin.repaint();
    picoWinHidKeyboard.cancelRepeat();
  }
}

#ifdef ZX_PAD_MAP
// In the menu the pad is a keyboard: A is Enter, B (X on some two-button pads) is Escape, the shoulder
// buttons are Page Up and Down. Select + Start open and close it anywhere.
void __not_in_flash_func(process_joystick)() {
  static hid_keyboard_report_t prev = { 0, 0, {0} };
  static uint32_t old = 0;
  static bool wait = false;
  joystick.poll();
#ifdef ZX_PANEL
  int32_t row, col;
  if (ZxPanelKeyTap(row, col) && showMenu && !toggleMenu) {
    picoRootWin.tapKey(row, col);
    return;
  }
#endif
  const uint32_t pads = joystick.pads();
  if (padMap.takeKeyboard() && !showMenu && !toggleMenu) {
    picoRootWin.showKeyboard();
    toggleMenu = true;
    wait = false;
    old = pads;
    picoRootWin.repaint();
    picoWinHidKeyboard.cancelRepeat();
    return;
  }
  if (pads == old) return;
  const uint32_t both = (1u << ZxPadSelect) | (1u << ZxPadStart);
  const bool toggle = (pads & both) == both && (old & both) != both;
  old = pads;
  if (!pads) wait = false;
  int r = 0;
  if (toggle) {
    r = 1;
    wait = true;
  }
  else if (showMenu) {
    static const uint8_t KEYS[ZxPadButtons] = {
      HID_KEY_ARROW_UP, HID_KEY_ARROW_DOWN, HID_KEY_ARROW_LEFT, HID_KEY_ARROW_RIGHT,
      HID_KEY_ENTER, HID_KEY_ESCAPE, HID_KEY_ESCAPE, 0, HID_KEY_PAGE_UP, HID_KEY_PAGE_DOWN, 0, 0 };
    hid_keyboard_report_t now = { 0, 0, {0} };
    uint32_t n = 0;
    if (!wait) for (uint32_t i = 0; i < ZxPadButtons && n < 6; ++i)
      if ((pads & (1u << i)) && KEYS[i]) now.keycode[n++] = KEYS[i];
    r = picoWinHidKeyboard.processHidReport(&now, &prev);
    prev = now;
  }
  if (r) {
    prev = hid_keyboard_report_t { 0, 0, {0} };
    toggleMenu = true;
    picoRootWin.repaint();
    picoWinHidKeyboard.cancelRepeat();
  }
}
#else
void __not_in_flash_func(process_joystick)() {
  int r;
  if (showMenu) {
    r = picoWinHidKeyboard.processJoystick(joystick.joy1());
  }
  else {
    r = picoWinHidKeyboard.processJoystickMenuEnter(joystick.joy1());
  }
  if (r) {
    toggleMenu = true;
    picoRootWin.repaint();
    picoWinHidKeyboard.cancelRepeat();
  }
}
#endif

void __not_in_flash_func(ZxRenderLoopCallbackLine)(int32_t y) {
  #ifdef USE_KEY_MATRIX
    zx_keyscan_row();
  #endif
}

void __not_in_flash_func(ZxRenderLoopCallbackMenu)(bool state) {
  #ifdef USE_KEY_MATRIX
  joystickMatrix.enabled(!showMenu);
    zx_menu_mode(showMenu);
  #endif
}

#if defined(USE_PS2_KBD)
static Ps2Kbd ps2kbd(
  pio1,
  PS2KBD_GPIO, // Was 6
  process_kbd_report
);
#endif

static volatile uint _frames = 0;

void core1_main() {

  ZxSpectrumVideoLoop(
      zxSpectrum,
      _frames,
      showMenu,
      toggleMenu,
      picoRootWin
  );

  while (1) 
    __wfi();
  __builtin_unreachable();
}

#define CPU_STEP_LOOP 100

void __not_in_flash_func(main_loop)() {
  
  unsigned int lastInterruptFrame = _frames;
  
  uint frames = 0;
  
  while (1) {
    tuh_task();
#ifdef USE_PS2_KBD
    ps2kbd.tick();
#endif
#ifdef USE_KEY_MATRIX
    hid_keyboard_report_t const *curr;
    hid_keyboard_report_t const *prev;
    zx_keyscan_get_hid_reports(&curr, &prev);
    process_picomputer_kbd_report(curr, prev);
#endif
    process_joystick();

    if (!showMenu) {
      for (int i = 0; i < CPU_STEP_LOOP; ++i) {
        if (lastInterruptFrame != _frames) {
          lastInterruptFrame = _frames;
          zxSpectrum.vsync();
#ifdef ZX_PAD_MAP
          picoRootWin.frame();
#endif
        }
        zxSpectrum.step();
      }
    }
    else {
      picoWinHidKeyboard.processKeyRepeat();
      if (frames != _frames) {
        frames = _frames;
        picoDisplay.refresh();
      }
    }
  }
}

#ifdef ZX_BOOTLOADER
// boot2 did not run: the flash still has the timing of the boot loader. The
// formula of pico_shared, for the 270 MHz of the 50 Hz picture: 90 MHz.
static void __no_inline_not_in_flash_func(flash_timing)() {
  qmi_hw->m[0].timing = 0x60000000u | (14u << 11) | (2u << 8) | 3u;
  __dmb();
}
#endif

#ifdef ZX_PSRAM_CS
// The PSRAM shares the flash's bus. It is not used here, and the reset of the
// pads left its chip select to a pull-down: keep it deselected.
#include "pico/runtime_init.h"
static void psram_deselect() {
  gpio_init(ZX_PSRAM_CS);
  gpio_put(ZX_PSRAM_CS, 1);
  gpio_set_dir(ZX_PSRAM_CS, GPIO_OUT);
}
PICO_RUNTIME_INIT_FUNC_RUNTIME(psram_deselect, "00102");
#endif

#if CFG_TUH_RPI_PIO_USB
static void usb_start() {
  // The USB-C port next to the HDMI one of the RP2350-PiZero is wired to GPIO.
  // After the display, which has claimed its DMA channels and state machines.
  pio_usb_configuration_t pio_cfg = PIO_USB_DEFAULT_CONFIG;
  const int usb_dma = dma_claim_unused_channel(true);
  dma_channel_unclaim(usb_dma); // Pico-PIO-USB claims it itself
  pio_cfg.tx_ch = usb_dma;
  pio_cfg.pio_rx_num = PIO_USB_USE_PIO;
  pio_cfg.pio_tx_num = PIO_USB_USE_PIO;
  pio_cfg.pin_dp = PICO_DEFAULT_PIO_USB_DP_PIN;
  pio_cfg.skip_alarm_pool = true;
  tuh_configure(BOARD_TUH_RHPORT, TUH_CFGID_RPI_PIO_USB_CONFIGURATION, &pio_cfg);
  // What tuh_hid_app_startup() does, less board_init(): with PIO-USB that one
  // sets clk_sys to 120 MHz, and the picture would be gone.
  tuh_hid_set_default_protocol(HID_PROTOCOL_REPORT);
  tuh_init(BOARD_TUH_RHPORT);
  pio_usb_frame_start();
}
#endif

int main() {
#ifdef ZX_BOOTLOADER
  flash_timing();
#endif
  pico_set_core_voltage();

  // Try to use the general settings for video and audio defaults
  // This will start up the SD card before the system frequency is decided
  ZxSpectrumSettingValues settings;
#ifdef ZX_BOOTLOADER
  // The picture first and the card later, with a line on the screen for every
  // step: there is one video driver, so nothing on the card can change it.
  zxSpectrumSettings.defaults(&settings);
#ifdef ZX_PANEL
  // An ILI9341 when one answers, DVI if not
  if (ZxPanelDetect()) settings.videoDriverDefault = zx_spectrum_video_driver_lcd_index;
#endif
#else
  zxSpectrumSettings.load(&settings);
#endif
  setZxSpectrumVideoDriver((zx_spectrum_video_driver_enum_t)settings.videoDriverDefault);  

#ifdef USE_KEY_MATRIX
  // Initialise the keyboard scan
  zx_keyscan_init();
  if(zx_fire_raw()) ZxSpectrumVideoNext();
#endif

  // Not that the following sets the system clock
  ZxSpectrumVideoInit();
#ifdef ZX_PANEL
  if (ZxPanelActive() && sdCard0.mount()) ZxPanelOptions();
#endif

  setup_default_uart();

#if CFG_TUH_RPI_PIO_USB
  // started below, once there is a picture
#else
  tuh_hid_app_startup();
#endif

#ifdef USE_PS2_KBD
  ps2kbd.init_gpio();
#endif

#ifndef ZX_NO_LED
  gpio_init(LED_PIN);
  gpio_set_dir(LED_PIN, GPIO_OUT);
#endif
#ifdef NESPAD_ENABLE  
  joystickNespad.init();
#endif
#ifdef ZX_PAD_MAP
  joystick.init();
  keyboard1.padMap(&padMap);
  picoRootWin.padMap(&padMap);
  picoRootWin.onClose([&]() { toggleMenu = showMenu; });
#endif
  picoRootWin.refresh([&]() { picoDisplay.refresh(); });
  picoRootWin.snapLoaded([&](const char *name) {
      toggleMenu = showMenu;
    }
  );
  // TZX tape option handlers
  zxSpectrum.tzxOptionHandlers(
    [&]() { // Clear options
      picoRootWin.clearTzxOptions();
    },
    [&](const char *s) { // Add option
      picoRootWin.addTzxOption(s);
    },
    [&]() { // Show options
      picoRootWin.showTzxOptions();
      toggleMenu = !showMenu;
    }
  );
  picoRootWin.tzxOption(
    [&](uint32_t option) {
      zxSpectrum.tzxOption(option);
      toggleMenu = !showMenu;
    }
  );
  snapFileLoop.set(&picoRootWin);
  quickSave.set(&picoRootWin);

  keyboard1.setZxSpectrum(&zxSpectrum);
  keyboard2.setZxSpectrum(&zxSpectrum);

  // Initialise the menu renderer
  pcw_init_renderer();
  
  // Setup the default audio driver
  zxSpectrum.setAudioDriver(zxSpectrumAudioInit((zx_spectrum_audio_driver_enum_t)settings.audioDriverDefault[settings.videoDriverDefault]));

  printf("Core 1 start\n");
  
  multicore_launch_core1(core1_main);
  
#if CFG_TUH_RPI_PIO_USB
  picoRootWin.showMessage([=](PicoPen *pen) {
    pen->printAtF(3, 1, false, "Starting USB...");
  });
  picoDisplay.refresh();
  usb_start();
  picoRootWin.removeMessage();
#endif
  picoRootWin.showMessage([=](PicoPen *pen) {
    pen->printAtF(3, 1, false, "Reading from SD card...");
  });
          
  picoDisplay.refresh();
  
  printf("SD mount\n");

  if (sdCard0.mount()) {

    // Create folders on the SD card if they are missing etc.
    picoRootWin.initialise();

    // Load quick save slot 1 if present
    quickSave.load(&zxSpectrum, 0);
    
    bool isKiosk = zxSpectrumKisok.isKiosk();
    keyboard1.setKiosk(isKiosk);
    keyboard2.setKiosk(isKiosk);
  }

  showMenu = false;
  picoRootWin.removeMessage();

  printf("Main loop\n");
  main_loop();
  
  __builtin_unreachable();
}
