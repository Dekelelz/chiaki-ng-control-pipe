// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
//
// Not part of upstream chiaki-ng. Added in the chiaki-ng-control-pipe fork on 2026-11-24.
// See include/controlchannel.h and docs/control-pipe.md.

#include <controlchannel.h>

#include <QByteArray>
#include <QMutexLocker>

#include <cstring>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

// Messages are: type (1 byte), length (1 byte), payload (length bytes), little endian.
enum : uint8_t
{
	// from the other program
	MSG_HELLO = 0x01,     // u8 version
	MSG_STATE = 0x02,     // u16 buttons, u8 l2, u8 r2, i16 lx, i16 ly, i16 rx, i16 ry
	MSG_BYE = 0x03,       // let go of everything
	MSG_SIGNIN = 0x04,    // version 2: u8 part, u8 parts, then that part of PSN's redirect address
	MSG_PICTURE = 0x05,   // version 4: u8 on, u8 sharpness, i8 contrast, i8 colour, i8 brightness; version 5 adds
	                      // i8 shadows, i8 highlights, i8 warmth, i8 tint, i8 dark parts' colour, i8 bright parts' colour
	MSG_LINK = 0x06,      // version 4: 8 bytes account number, then the PS5's 8 numbers as ASCII digits
	// to the other program
	EVT_HELLO = 0x81,     // u8 version
	EVT_STREAM = 0x82,    // u8 on, u8 reason, utf-8 text
	EVT_RUMBLE = 0x83,    // u8 left, u8 right
	EVT_TRIGGERS = 0x84,  // u8 type_left, u8 type_right, 10 bytes left, 10 bytes right
	EVT_HAPTICS = 0x85,   // u8 level (not sent yet)
	EVT_BLOCKED = 0x86,   // u8 on
	EVT_PIN = 0x87,       // nothing
	EVT_STAGE = 0x88,     // version 2: u8 stage, utf-8 text
	EVT_SIGNIN_URL = 0x89, // version 2: u8 part, u8 parts, then that part of the PSN sign-in address
	EVT_RENDERER = 0x8A,   // version 3: u8 way of drawing (1 Vulkan, 2 OpenGL), u8 chosen by this program itself (0 no, 1 for this run, 2 and saved)
	EVT_RENDERER_LOST = 0x8B, // version 3: utf-8 text, why Vulkan stopped working; this program closes after it
	EVT_PICTURE = 0x8C     // version 4: u8 state of the picture controls (0 off, 1 drawn, 2 can't be drawn)
};

static const int SIGNIN_PART = 200;
static const int SIGNIN_MAX_PARTS = 16;
static const int LINK_ACCOUNT_SIZE = 8;
static const int LINK_PIN_DIGITS = 8;

static ControlChannel *g_instance = nullptr;

ControlChannel *ControlChannel::Instance()
{
	return g_instance;
}

bool ControlChannel::Create(const QString &pipe_name)
{
#ifdef _WIN32
	if(g_instance)
		return false;
	if(pipe_name.isEmpty() || pipe_name.size() > 128)
		return false;
	for(const QChar c : pipe_name)
	{
		const ushort u = c.unicode();
		const bool ok = (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9') || u == '_' || u == '-';
		if(!ok)
			return false;   // nothing that could point outside \\.\pipe\ on this PC
	}
	g_instance = new ControlChannel(pipe_name);
	return true;
#else
	(void)pipe_name;
	return false;
#endif
}

ControlChannel::ControlChannel(const QString &pipe_name)
	: QObject(nullptr), name(pipe_name)
{
	chiaki_controller_state_set_idle(&state);
#ifdef _WIN32
	stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	thread = std::thread([this] { Run(); });
#endif
}

ControlChannel::~ControlChannel()
{
	stop.store(true);
#ifdef _WIN32
	if(stop_event)
		SetEvent((HANDLE)stop_event);
	if(thread.joinable())
		thread.join();
	if(stop_event)
		CloseHandle((HANDLE)stop_event);
#endif
}

ChiakiControllerState ControlChannel::State()
{
	QMutexLocker locker(&state_mutex);
	return state;
}

void ControlChannel::SetState(const ChiakiControllerState *new_state)
{
	{
		QMutexLocker locker(&state_mutex);
		if(new_state)
			state = *new_state;
		else
			chiaki_controller_state_set_idle(&state);
	}
	emit StateChanged();
}

// The state message uses the common XInput button layout, plus two bits that layout leaves
// free for the two buttons only a PlayStation controller has. Sticks: right and up are positive.
static void DecodeState(const uint8_t *p, ChiakiControllerState *out)
{
	chiaki_controller_state_set_idle(out);
	const uint16_t b = (uint16_t)(p[0] | (p[1] << 8));
	uint32_t buttons = 0;
	if(b & 0x0001) buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_UP;
	if(b & 0x0002) buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_DOWN;
	if(b & 0x0004) buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_LEFT;
	if(b & 0x0008) buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_RIGHT;
	if(b & 0x0010) buttons |= CHIAKI_CONTROLLER_BUTTON_OPTIONS;
	if(b & 0x0020) buttons |= CHIAKI_CONTROLLER_BUTTON_SHARE;
	if(b & 0x0040) buttons |= CHIAKI_CONTROLLER_BUTTON_L3;
	if(b & 0x0080) buttons |= CHIAKI_CONTROLLER_BUTTON_R3;
	if(b & 0x0100) buttons |= CHIAKI_CONTROLLER_BUTTON_L1;
	if(b & 0x0200) buttons |= CHIAKI_CONTROLLER_BUTTON_R1;
	if(b & 0x0400) buttons |= CHIAKI_CONTROLLER_BUTTON_PS;
	if(b & 0x0800) buttons |= CHIAKI_CONTROLLER_BUTTON_TOUCHPAD;
	if(b & 0x1000) buttons |= CHIAKI_CONTROLLER_BUTTON_CROSS;
	if(b & 0x2000) buttons |= CHIAKI_CONTROLLER_BUTTON_MOON;
	if(b & 0x4000) buttons |= CHIAKI_CONTROLLER_BUTTON_BOX;
	if(b & 0x8000) buttons |= CHIAKI_CONTROLLER_BUTTON_PYRAMID;
	out->buttons = buttons;
	out->l2_state = p[2];
	out->r2_state = p[3];
	auto axis = [p](int i) { return (int16_t)(uint16_t)(p[i] | (p[i + 1] << 8)); };
	// the console's "up" is negative
	auto flip = [](int16_t v) { return (int16_t)(v == INT16_MIN ? INT16_MAX : -v); };
	out->left_x = axis(4);
	out->left_y = flip(axis(6));
	out->right_x = axis(8);
	out->right_y = flip(axis(10));
}

// The numbers of a PICTURE message, each inside its range. What an older program doesn't send stays 0.
static ControlChannel::PictureLook DecodePicture(const uint8_t *p, size_t size)
{
	auto around = [p, size](size_t at) {
		const int v = at < size ? (int)(int8_t)p[at] : 0;
		return v < -50 ? -50 : (v > 50 ? 50 : v);
	};
	ControlChannel::PictureLook look;
	look.on = p[0] != 0;
	look.sharpness = p[1] > 100 ? 100 : (int)p[1];
	look.contrast = around(2);
	look.colour = around(3);
	look.brightness = around(4);
	look.shadows = around(5);
	look.highlights = around(6);
	look.warmth = around(7);
	look.tint = around(8);
	look.dark = around(9);
	look.bright = around(10);
	return look;
}

ControlChannel::PictureLook ControlChannel::Picture() const
{
	QMutexLocker lock(&picture_mutex);
	return picture;
}

void ControlChannel::HandleMessage(uint8_t type, const uint8_t *payload, size_t size)
{
	switch(type)
	{
		case MSG_HELLO:
			peer_version.store(size >= 1 ? payload[0] : 1);
			signin_parts.clear();
			signin_next = 0;
			attached.store(true);
			emit PeerChanged();
			TellAgain();
			break;
		case MSG_SIGNIN:
			// parts in order, 0 first; anything else starts over
			if(size >= 2 && attached.load())
			{
				const int index = payload[0], count = payload[1];
				if(index == 0)
				{
					signin_parts.clear();
					signin_next = 0;
				}
				if(count < 1 || count > SIGNIN_MAX_PARTS || index != signin_next || index >= count)
				{
					signin_parts.clear();
					signin_next = 0;
					break;
				}
				signin_parts.append((const char *)payload + 2, (int)(size - 2));
				signin_next = index + 1;
				if(signin_next == count)
				{
					const QString url = QString::fromUtf8(signin_parts);
					signin_parts.clear();
					signin_next = 0;
					emit SignInReceived(url);
				}
			}
			break;
		case MSG_PICTURE:
			if(size >= 5 && attached.load())
			{
				const PictureLook look = DecodePicture(payload, size);
				QMutexLocker lock(&picture_mutex);
				picture = look;
			}
			break;
		case MSG_LINK:
			if(size == LINK_ACCOUNT_SIZE + LINK_PIN_DIGITS && attached.load())
			{
				uint pin = 0;
				bool digits = true;
				for(int i = 0; i < LINK_PIN_DIGITS; i++)
				{
					const uint8_t c = payload[LINK_ACCOUNT_SIZE + i];
					digits = digits && c >= '0' && c <= '9';
					pin = pin * 10 + (uint)(c - '0');
				}
				if(digits)
					emit LinkReceived(QByteArray((const char *)payload, LINK_ACCOUNT_SIZE), pin);
			}
			break;
		case MSG_STATE:
			if(size >= 12 && attached.load())
			{
				ChiakiControllerState s;
				DecodeState(payload, &s);
				SetState(&s);
			}
			break;
		case MSG_BYE:
			SetState(nullptr);
			break;
		default:
			break;   // a newer program may send more; skip what we don't know
	}
}

void ControlChannel::SendStream(bool on, uint8_t reason, const QString &reason_str)
{
	QByteArray p;
	p.append((char)(on ? 1 : 0));
	p.append((char)reason);
	p.append(reason_str.toUtf8().left(200));
	Write(EVT_STREAM, (const uint8_t *)p.constData(), (size_t)p.size());
}

void ControlChannel::SendRumble(uint8_t left, uint8_t right)
{
	const uint8_t p[2] = { left, right };
	Write(EVT_RUMBLE, p, sizeof(p));
}

void ControlChannel::SendTriggers(uint8_t type_left, const uint8_t *left, uint8_t type_right, const uint8_t *right)
{
	uint8_t p[22];
	p[0] = type_left;
	p[1] = type_right;
	memcpy(p + 2, left, 10);
	memcpy(p + 12, right, 10);
	Write(EVT_TRIGGERS, p, sizeof(p));
}

void ControlChannel::SendBlocked(bool blocked)
{
	const uint8_t p[1] = { (uint8_t)(blocked ? 1 : 0) };
	Write(EVT_BLOCKED, p, sizeof(p));
}

void ControlChannel::SendPinRequest()
{
	Write(EVT_PIN, nullptr, 0);
}

void ControlChannel::SendStage(uint8_t stage, const QString &text)
{
	const QByteArray t = text.toUtf8().left(200);
	{
		QMutexLocker locker(&stage_mutex);
		if(stage == StageWindow)
		{
			if(window_shown)
				return;
			window_shown = true;
		}
		else
		{
			// the outcome of a sign-in or a LINK is said every time: the other program waits for it
			if(stage == last_stage && t == last_stage_text && stage != StageSignedIn && stage != StageSignInFailed
				&& stage != StageLinkFailed)
				return;
			last_stage = stage;
			last_stage_text = t;
		}
	}
	QByteArray p;
	p.append((char)stage);
	p.append(t);
	Write(EVT_STAGE, (const uint8_t *)p.constData(), (size_t)p.size());
}

void ControlChannel::SendSignInUrl(const QString &url)
{
	const QByteArray u = url.toUtf8();
	{
		QMutexLocker locker(&stage_mutex);
		signin_url = u;
	}
	WriteSignInUrl(u);
}

void ControlChannel::SendRenderer(bool opengl, int chose)
{
	const uint8_t p[2] = { (uint8_t)(opengl ? 2 : 1), (uint8_t)((chose == 1 || chose == 2) ? chose : 0) };
	{
		QMutexLocker locker(&stage_mutex);
		renderer_way = p[0];
		renderer_chose = p[1];
	}
	Write(EVT_RENDERER, p, sizeof(p));
}

bool ControlChannel::SendRendererLost(const QString &reason)
{
	if(PeerVersion() < 3)
		return false;
	const QByteArray t = reason.toUtf8().left(200);
	return Write(EVT_RENDERER_LOST, (const uint8_t *)t.constData(), (size_t)t.size());
}

void ControlChannel::SendPicture(uint8_t now)
{
	{
		QMutexLocker locker(&stage_mutex);
		picture_state = now;
	}
	Write(EVT_PICTURE, &now, 1);
}

void ControlChannel::WriteSignInUrl(const QByteArray &u)
{
	const int count = (int)((u.size() + SIGNIN_PART - 1) / SIGNIN_PART);
	if(count < 1 || count > SIGNIN_MAX_PARTS)
		return;
	for(int i = 0; i < count; i++)
	{
		QByteArray p;
		p.append((char)i);
		p.append((char)count);
		p.append(u.mid(i * SIGNIN_PART, SIGNIN_PART));
		Write(EVT_SIGNIN_URL, (const uint8_t *)p.constData(), (size_t)p.size());
	}
}

// The other program has just said hello: what it may have missed, said again
void ControlChannel::TellAgain()
{
	bool shown;
	int stage, controls;
	uint8_t drawn[2];
	QByteArray text, url;
	{
		QMutexLocker locker(&stage_mutex);
		shown = window_shown;
		stage = last_stage;
		text = last_stage_text;
		url = signin_url;
		drawn[0] = renderer_way;
		drawn[1] = renderer_chose;
		controls = picture_state;
	}
	if(drawn[0])
		Write(EVT_RENDERER, drawn, sizeof(drawn));
	if(controls >= 0)
	{
		const uint8_t p[1] = { (uint8_t)controls };
		Write(EVT_PICTURE, p, 1);
	}
	if(shown)
	{
		const uint8_t p[1] = { (uint8_t)StageWindow };
		Write(EVT_STAGE, p, 1);
	}
	if(stage < 0)
		return;
	if(stage == StageSignIn)
		WriteSignInUrl(url);
	QByteArray p;
	p.append((char)stage);
	p.append(text);
	Write(EVT_STAGE, (const uint8_t *)p.constData(), (size_t)p.size());
}

#ifdef _WIN32

bool ControlChannel::Write(uint8_t type, const uint8_t *payload, size_t size)
{
	if(size > 255)
		return false;
	uint8_t buf[2 + 255];
	buf[0] = type;
	buf[1] = (uint8_t)size;
	if(size)
		memcpy(buf + 2, payload, size);

	QMutexLocker locker(&write_mutex);
	if(!pipe)
		return false;
	OVERLAPPED ov;
	memset(&ov, 0, sizeof(ov));
	ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	if(!ov.hEvent)
		return false;
	bool ok = false;
	if(WriteFile((HANDLE)pipe, buf, (DWORD)(2 + size), nullptr, &ov) || GetLastError() == ERROR_IO_PENDING)
	{
		if(WaitForSingleObject(ov.hEvent, 200) == WAIT_OBJECT_0)
		{
			DWORD done = 0;
			ok = GetOverlappedResult((HANDLE)pipe, &ov, &done, FALSE) && done == (DWORD)(2 + size);
		}
		else
		{
			CancelIoEx((HANDLE)pipe, &ov);
			WaitForSingleObject(ov.hEvent, 1000);
		}
	}
	CloseHandle(ov.hEvent);
	return ok;
}

void ControlChannel::Run()
{
	const std::wstring path = L"\\\\.\\pipe\\" + name.toStdWString();
	while(!stop.load())
	{
		// SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS: whoever owns the pipe learns nothing about us
		HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
				FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, nullptr);
		if(h == INVALID_HANDLE_VALUE)
		{
			// the other program isn't there (yet, or any more): look again in a moment
			if(WaitForSingleObject((HANDLE)stop_event, 500) == WAIT_OBJECT_0)
				break;
			continue;
		}
		{
			QMutexLocker locker(&write_mutex);
			pipe = h;
		}
		const uint8_t version = PROTOCOL_VERSION;
		Write(EVT_HELLO, &version, 1);

		uint8_t buffer[1024];
		size_t have = 0;
		HANDLE read_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		bool alive = read_event != nullptr;
		while(alive && !stop.load())
		{
			OVERLAPPED ov;
			memset(&ov, 0, sizeof(ov));
			ov.hEvent = read_event;
			ResetEvent(read_event);
			if(!ReadFile(h, buffer + have, (DWORD)(sizeof(buffer) - have), nullptr, &ov) && GetLastError() != ERROR_IO_PENDING)
				break;
			HANDLE waits[2] = { read_event, (HANDLE)stop_event };
			if(WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0)
			{
				CancelIoEx(h, &ov);
				WaitForSingleObject(read_event, 1000);
				break;
			}
			DWORD got = 0;
			if(!GetOverlappedResult(h, &ov, &got, FALSE) || got == 0)
				break;
			have += got;
			size_t at = 0;
			while(have - at >= 2)
			{
				const size_t n = buffer[at + 1];
				if(have - at - 2 < n)
					break;
				HandleMessage(buffer[at], buffer + at + 2, n);
				at += 2 + n;
			}
			memmove(buffer, buffer + at, have - at);
			have -= at;
		}
		if(read_event)
			CloseHandle(read_event);
		{
			QMutexLocker locker(&write_mutex);
			pipe = nullptr;
		}
		CloseHandle(h);
		// the other program is gone: nothing stays held
		attached.store(false);
		peer_version.store(0);
		emit PeerChanged();
		SetState(nullptr);
	}
}

#else // not Windows: the option is refused in Create(), so none of this is reached

bool ControlChannel::Write(uint8_t, const uint8_t *, size_t) { return false; }
void ControlChannel::Run() {}

#endif
