// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
//
// Not part of upstream chiaki-ng. Added in the chiaki-ng-control-pipe fork on 2026-11-24.
//
// An optional local control channel. When the program is started with
// `--control-pipe <name>`, it connects to the named pipe \\.\pipe\<name>, which another
// program on the same PC has created, and takes controller state from it. That state is
// combined with the keyboard and with any real controller, exactly like one more controller.
// Without the option nothing here runs. The message format is described in docs/control-pipe.md.

#ifndef CHIAKI_CONTROLCHANNEL_H
#define CHIAKI_CONTROLCHANNEL_H

#include <chiaki/controller.h>

#include <QByteArray>
#include <QObject>
#include <QMutex>
#include <QString>

#include <atomic>
#include <cstdint>
#include <thread>

class ControlChannel : public QObject
{
	Q_OBJECT

	public:
		static const uint8_t PROTOCOL_VERSION = 5;

		// Version 2: where this program is, for the other program to guide the player (docs/control-pipe.md)
		enum Stage : uint8_t
		{
			StageWindow = 1,        // the window has shown its first picture
			StageSignIn = 2,        // PSN sign-in needed; the sign-in address was sent just before
			StageSignedIn = 3,
			StageSignInFailed = 4,  // text: why
			StageLooking = 5,       // the console list; text: how many PS5s were found ("0", "2", ...)
			StageWaking = 6,
			StageLinking = 7,
			StageLinked = 8,
			StageConnecting = 9,
			StageError = 10,        // text: what this program showed
			StageLinkFailed = 11    // version 4: linking with the numbers from LINK didn't work; text: why
		};

		// Versions 4 and 5: the picture controls the other program asked for. What the numbers mean, and how
		// they are drawn: docs/control-pipe.md and gui/res/shaders/PictureControls.glsl.
		struct PictureLook
		{
			bool on = false;
			int sharpness = 0;      // 0 to 100
			int contrast = 0;       // -50 to 50, as the two below
			int colour = 0;
			int brightness = 0;
			int shadows = 0;        // version 5, from here down
			int highlights = 0;
			int warmth = 0;
			int tint = 0;
			int dark = 0;           // the colour of the dark parts
			int bright = 0;         // the colour of the bright parts
		};
		enum PictureState : uint8_t
		{
			PictureOff = 0,         // nobody asked, or no picture yet
			PictureDrawn = 1,
			PictureRefused = 2      // this window can't draw them
		};

		// The one channel of this process, or nullptr when --control-pipe was not given.
		static ControlChannel *Instance();
		// Called once from main(). Returns false (and creates nothing) for a name that isn't
		// 1 to 128 characters of A-Z a-z 0-9 _ - or on a system without named pipes.
		static bool Create(const QString &pipe_name);

		~ControlChannel();

		// The state the other program holds right now; idle while nothing is connected.
		ChiakiControllerState State();
		bool Attached() const { return attached.load(); }
		// The version the other program said in its HELLO; 0 while nothing is attached.
		uint8_t PeerVersion() const { return peer_version.load(); }
		// Version 4. Read by the drawing thread before every picture. It stays when the other program leaves:
		// the picture doesn't jump while a game is running.
		PictureLook Picture() const;

		// Reports to the other program. Safe from any thread; dropped while nothing is connected.
		void SendStream(bool on, uint8_t reason, const QString &reason_str);
		void SendRumble(uint8_t left, uint8_t right);
		void SendTriggers(uint8_t type_left, const uint8_t *left, uint8_t type_right, const uint8_t *right);
		void SendBlocked(bool blocked);
		void SendPinRequest();
		// Version 2. A stage is sent once per change, and the last one again when the other program
		// (re)attaches. The sign-in address goes in parts of up to 200 bytes.
		void SendStage(uint8_t stage, const QString &text = QString());
		void SendSignInUrl(const QString &url);
		// Version 3. How this program's window draws, and whether it chose OpenGL by itself: 0 = no (it was
		// asked for, or it is the saved setting), 1 = yes, for this run only (Vulkan could not start; the
		// saved setting is still Vulkan), 2 = yes, and it is saved (the last start closed while starting
		// Vulkan). Said once the window knows, and again when the other program (re)attaches.
		void SendRenderer(bool opengl, int chose);
		// Version 3. Vulkan stopped working while the window was open. Without a control pipe this program
		// then starts a copy of itself that draws with OpenGL. A copy is a process the other program did
		// not start, and a pipe that checks who connects turns it away: a window nobody can use. So a peer
		// that said version 3 or more is told why, and starts the next one itself. Returns false when
		// nobody was told (no peer, an older one, or the pipe is gone): the caller starts the copy as before.
		bool SendRendererLost(const QString &reason);
		// Version 4. Whether the picture controls are drawn. Said when it changes, and again when the
		// other program (re)attaches.
		void SendPicture(uint8_t picture_state);

	signals:
		// The state changed (or the other program left). Emitted from the channel's own thread:
		// connect with Qt::QueuedConnection.
		void StateChanged();
		// The other program said hello or left (PeerVersion() changed). From the channel's own thread.
		void PeerChanged();
		// Version 2: the other program's window caught PSN's redirect after the player signed in there.
		// From the channel's own thread: connect with Qt::QueuedConnection.
		void SignInReceived(const QString &url);
		// Version 4: link the PS5 that shows its Link Device page, with the account's number (8 bytes, as
		// Remote Play writes it) and the 8 numbers the PS5 shows. Same thread, same kind of connection.
		void LinkReceived(const QByteArray &account_id, uint pin);

	private:
		explicit ControlChannel(const QString &pipe_name);
		void Run();
		void SetState(const ChiakiControllerState *new_state);
		void HandleMessage(uint8_t type, const uint8_t *payload, size_t size);
		bool Write(uint8_t type, const uint8_t *payload, size_t size);
		void WriteSignInUrl(const QByteArray &url);
		void TellAgain();

		QString name;
		QMutex state_mutex;
		ChiakiControllerState state;
		std::atomic<bool> attached{false};
		std::atomic<uint8_t> peer_version{0};
		QByteArray signin_parts;     // the channel's thread only
		int signin_next = 0;
		mutable QMutex picture_mutex;         // held for a copy only: the drawing thread waits for it
		PictureLook picture;
		QMutex stage_mutex;          // guards the seven below
		int last_stage = -1;
		QByteArray last_stage_text;
		bool window_shown = false;
		QByteArray signin_url;
		uint8_t renderer_way = 0;    // 0 until the window knows, then 1 Vulkan or 2 OpenGL
		uint8_t renderer_chose = 0;  // see SendRenderer
		int picture_state = -1;      // -1 until there was something to say about it
		std::atomic<bool> stop{false};
		std::thread thread;

		QMutex write_mutex;
		void *pipe = nullptr;        // HANDLE; guarded by write_mutex when written to or replaced
		void *stop_event = nullptr;  // HANDLE; set to end the thread
};

#endif // CHIAKI_CONTROLCHANNEL_H
