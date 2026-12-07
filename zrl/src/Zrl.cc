//  -*- mode:c++; indent-tabs-mode:t; tab-width:8; c-basic-offset:2; -*-
//  vi: noet ts=8 sw=2 cino=+0,(s,l1,m1,g0,N-s,j1,U1,W2,i2

// (c) Copyright 2024 Huw Rogers
// This code is licensed by the MIT license (see LICENSE for details)

// command line interface

#include <zof/Zrl.hh>

#include <zof/ZuDerive.hh>

#include <zof/ZmSingleton.hh>
#include <zof/ZmAtomic.hh>
#include <zof/ZmLock.hh>
#include <zof/ZmGuard.hh>
#include <zof/ZmCondition.hh>

#include <zof/ZrlCLI.hh>
#include <zof/ZrlGlobber.hh>
#include <zof/ZrlHistory.hh>

namespace Zrl {

class ReadlineContext {
  using Lock = ZmLock;
  using Guard = ZmGuard<Lock>;
  ZuDerive(Cond, (ZmCondition<Lock>));

private:
  // Finite State Machine
  enum {
    Stopped,
    Opening,
    Editing,
    Processing
  };
  // 		 Stopped    Editing    Processing
  // 		 -------    -------    ----------
  // readline()  Editing               Editing
  // app.enter()            Processing
  // app.end()              Stopped
  // SIGINT                 Stopped
  // app.error()            Stopped
  // stop()                 Stopped    Stopped

public:
  static ReadlineContext *instance() {
    return ZmSingleton<ReadlineContext>::instance();
  }

  ReadlineContext() {
    m_cli.init(Zrl::App{
      .error = [this](ZuCSpan s) {
	std::cerr << s << '\n';
	// The opener holds m_lock while waiting for the result callback.
	auto state = m_state.load_();
	if (state != Opening && state != Stopped) stop();
      },
      .prompt = [this](Zrl::Prompt &s) {
	Guard guard(m_lock);
	if (m_prompt.mutable_()) s = ZuMv(m_prompt);
      },
      .enter = [this](ZuCSpan s) -> bool { return process(s); },
      .end = [this]() { stop(); },
      .sig = [this](int sig) -> bool {
	switch (sig) {
	  case SIGINT:
	    stop();
	    return true;
#ifdef _WIN32
	  case SIGQUIT:
	    GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, 0);
	    return true;
#endif
	  case SIGTSTP:
	    raise(sig);
	    return false;
	  default:
	    return false;
	}
      },
      .compInit = m_globber.initFn(),
      .compFinal = m_globber.finalFn(),
      .compStart = m_globber.startFn(),
      .compSubst = m_globber.substFn(),
      .compNext = m_globber.nextFn(),
      .histSave = m_history.saveFn(),
      .histLoad = m_history.loadFn()
    });
  }
  ~ReadlineContext() {
    m_cli.final();
  }

  void start(const char *prompt) {
    Guard guard(m_lock);
    if (prompt) m_prompt.copy(prompt);
    if (m_state == Stopped) start_();
  }
private:
  void start_() {
    m_state = Opening;
    if (!m_cli.open()) {
      m_state = Stopped;
      m_cond.broadcast();
      return;
    }
    m_cli.start();
    m_state = Editing;
    m_cond.broadcast();
    while (m_state == Editing) m_cond.wait();
  }

  void stop_() {
    m_cli.stop();
    m_cli.close();
  }

public:
  void stop() {
    Guard guard(m_lock);
    m_state = Stopped;
    m_cond.broadcast();
  }

  bool running() {
    Guard guard(m_lock);
    return m_state != Stopped;
  }

private:
  void edit_() {
    m_state = Editing;
    m_cond.broadcast();
    while (m_state == Editing) m_cond.wait();
  }

  bool process(ZuCSpan s) {
    Guard guard(m_lock);
    {
      unsigned n = s.length();
      m_data = static_cast<char *>(::malloc(n + 1));
      memcpy(m_data, s.data(), n);
      m_data[n] = 0;
    }
    m_state = Processing;
    m_cond.broadcast();
    while (m_state == Processing) m_cond.wait();
    return m_state == Stopped;
  }

public:
  char *readline(const char *prompt) {
    Guard guard(m_lock);
    if (prompt) m_prompt.copy(prompt);
    switch (m_state) {
      case Stopped:
	start_();
	if (m_state == Stopped) return nullptr;
	break;
      case Processing:
	edit_();
	break;
      default:
	return nullptr;	// multiple overlapping readline() calls
    }
    if (m_state == Stopped) {
      stop_();
      return nullptr;
    }
    return m_data; // caller frees
  }

private:
  Lock		m_lock;
  Globber	m_globber;
  History	m_history{100};
  CLI		m_cli;
  Prompt	m_prompt;
  char		*m_data = nullptr;
  Cond		m_cond{m_lock};
  ZmAtomic<int>	m_state{Stopped};
};

} // Zrl

ZrlExtern char *Zrl_readline(const char *prompt)
{
  return Zrl::ReadlineContext::instance()->readline(prompt);
}

ZrlExtern void Zrl_start(const char *prompt)
{
  Zrl::ReadlineContext::instance()->start(prompt);
}

ZrlExtern void Zrl_stop()
{
  Zrl::ReadlineContext::instance()->stop();
}

ZrlExtern bool Zrl_running()
{
  return Zrl::ReadlineContext::instance()->running();
}
