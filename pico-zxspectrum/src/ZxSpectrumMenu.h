// SPDX-License-Identifier: MIT
// Copyright (c) 2026 fruit-bat
#pragma once

#include "PicoWin.h"
#include "PicoSelect.h"
#include "PicoOptionText.h"
#include "PicoQuickKeyAscii.h"
#include "PicoWiz.h" 
#include "SdCardFatFsSpi.h"
#include "PicoTextField.h"
#include "InputStream.h"
#include <functional>
#include "QuickSave.h"
#include "PicoExplorer.h"
#include "FatFsFilePath.h"

#include "PicoWizUtils.h"
#include "PicoWizExplorer.h"
#include "PicoSlider.h"
#include "PicoOnScreenKeyboard.h"
#include "ZxSpectrumSettings.h"
#ifdef ZX_PAD_MAP
#include "ZxPadMap.h"
#endif

class ZxSpectrum;

class ZxSpectrumMenu : public PicoWin {
private:
  int32_t _wizCol1Width;
  int32_t _wizCol2Width;
  int32_t _wizLeftMargin;
  int32_t _wizCols;
  int32_t _menuRowsPerItem;
  int32_t _explorerRowsPerFile;
  int32_t _explorerRows;
  uint8_t _videoDriverIndex;

  FatFsFilePath _pathZxSpectrum;
  FatFsFilePath _pathSnaps;
  FatFsFilePath _pathTapes;
  FatFsFilePath _pathQuickSaves;
  SdCardFatFsSpi *_sdCard;
  ZxSpectrum *_zxSpectrum;
  ZxSpectrumSettings *_zxSpectrumSettings;
  InputStream* _tis;

  PicoQuickKeyAscii _k1;
  PicoQuickKeyAscii _k2;
  PicoQuickKeyAscii _k3;
  PicoQuickKeyAscii _k4;
  PicoQuickKeyAscii _k5;
  PicoQuickKeyAscii _k6;
  PicoQuickKeyAscii _k7;
  PicoQuickKeyAscii _k8;
  PicoQuickKeyAscii _k9;
  PicoQuickKeyAscii _kV;
  PicoQuickKeyAscii _kK;
  PicoQuickKeyAscii _kS;
  PicoQuickKeyAscii _kQ;

  PicoWiz _wiz;
  PicoWizUtils _wizUtils;
  PicoSelect _main;

  PicoOption _tapePlayerOp;
  PicoOption _snapOp;
  PicoOption _freqOp;
  PicoOption _intSourceOp;
  PicoOptionText _audioOp;
  PicoOption _resetOp;
  PicoOption _joystickOp;
  PicoOption _mouseOp;
  
  PicoOption _settingsOp;
  PicoOption _keyboardOp;
  PicoOption _systemOp;
  PicoOption _quickSaveOp;

  PicoSelect _tapePlayer;
  PicoOptionText _chooseTapeOp;
  PicoOptionText _ejectTapeOp;
  PicoOption _pauseTapeOp;

  PicoWizExplorer _chooseTape;
  PicoWizExplorer _chooseSnap;

  PicoSelect _audioOptions;
  PicoOption _muteOp;
  PicoOption _audioOutOp;
  PicoOption _volumeOp;

  PicoSelect _reset;
  PicoOptionText _reset48kOp;
  PicoOptionText _reset128kOp;

  PicoSelect _joystick;
  PicoOptionText _joystickKempstonOp;
  PicoOptionText _joystickSinclairLROp;
  PicoOptionText _joystickSinclairRLOp;
#ifdef ZX_PAD_MAP
  PicoOptionText _joystickCursorOp;
  PicoOptionText _joystickQaopOp;
  PicoOptionText _joystickDefineOp;
  PicoOption _joystickSaveOp;
  PicoOptionText _tapeRun128Op;
  PicoOptionText _tapeRun48Op;
  PicoOptionText _tapeRewindOp;
#endif

  PicoSelect _mouse;
  PicoOptionText _mouseKempstonMouseOp;
  PicoOptionText _mouseKempstonJoystickOp;
  PicoOptionText _mouseSinclairJoystickLOp;
  PicoOptionText _mouseSinclairJoystickROp;

  PicoSelect _audioOutOptions;
  PicoOptionText _audioNullOp;
  PicoOptionText _audioPioPwmOp;
  PicoOptionText _audioPwmOp;
  PicoOptionText _audioI2sOp;
  PicoOptionText _audioHdmiOp;

  PicoOptionText _videoOp;
  PicoSelect _videoOptions;
  PicoOptionText _videoVgaOp;
  PicoOptionText _videoDviOp;
  PicoOptionText _videoLcdOp;

  PicoSelect _settings;
  PicoOptionText _settingsSaveOp;
  PicoOptionText _settingsLoadOp;

  PicoSelect _system;
  PicoOptionText _systemBootSelOp;

  PicoSlider _volume;
  PicoOnScreenKeyboard _keyboard;

  std::string _tapeName;
  std::string _snapName;

  PicoWin _devices;
  PicoSelect _tzxSelect;
  std::function<void(uint32_t option)> _tzxOption;
  std::function<void(const char *name)> _snapLoadedListener;
   
  void ejectTape();
  void loadTape(const char *path);
#ifdef ZX_PAD_MAP
  ZxPadMap *_padMap = 0;
  std::string _gamePath;  // the snapshot or tape in use, whose .cfg file this is
  std::string _tapePath;
  std::string _cfgState;  // for the menu: where the joystick settings came from
  int32_t _defining = -1; // the button whose key is being asked for
  bool _tapeStart = false;
  bool _tapeFast = false; // unmoderated until the tape has been read
  uint8_t _shift = 0;     // on the on-screen keyboard: 1 Caps Shift, 2 Symbol Shift
  std::function<void()> _closeListener;

  std::string cfgPath();
  void loadCfg(const char *path);
  bool readCfg(const char *path, const char *what);
  bool saveCfg();
  void defineKeys(int32_t step);
  void runTape(bool is128);
#endif
  void joystickMode(ZxSpectrumJoystickMode mode);
  
  static bool isZ80(const char* filename);
  static bool isSna(const char* filename);
  
  PicoQuickKeyAscii *getQuickKey(uint i);

public:
  void showMessage(std::function<void(PicoPen *pen)> message);
  void removeMessage();
  
  void showTzxOptions();
  void clearTzxOptions();
  void addTzxOption(const char *);
  void tzxOption(std::function<void(uint32_t option)> tzxOption) { _tzxOption = tzxOption; }
  void refresh(std::function<void()> refresh);
  void snapName(const char* name);
  void snapLoaded(std::function<void(const char *name)> listener) { _snapLoadedListener = listener; }
  void nextSnap(int d);
  void quickSave(int slot);
  void quickLoad(int slot);
  void setWizLayout(int32_t margin, int32_t cols1, int32_t cols2, int32_t w);
  void initialise();
#ifdef ZX_PAD_MAP
  void padMap(ZxPadMap *map) { _padMap = map; }
  // The on-screen keyboard, for a button that asks for it while a game runs
  void showKeyboard();
  void tapKey(int32_t row, int32_t col) { _keyboard.tap(row, col); }
  void onClose(std::function<void()> listener) { _closeListener = listener; }
  // Once a frame while the Spectrum runs
  void frame();
#endif
  void saveSettings();
  void loadSettings();
  
  ZxSpectrumMenu(
    SdCardFatFsSpi* sdCard,
    ZxSpectrum *zxSpectrum,
    ZxSpectrumSettings *settings
  );
};
