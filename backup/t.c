#define WIN32_LEAN_AND_MEAN
#include <stdio.h>
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>

#include <pthread.h>

#include "clib.h"
#include "cnet.h"

#define TRACKER_HOST "127.0.0.1"
#define TRACKER_PORT 10001

typedef struct {
    char *msg;
} MainWindowData;

void* THREAD_wait_for_tcp_messages(void *data);

LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	PAINTSTRUCT ps;
	HDC hdc;
    MainWindowData *data;
    CREATESTRUCT *cs;

	switch (msg) {
	case WM_CREATE:
        cs = (CREATESTRUCT *) lp;
        data = cs->lpCreateParams;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR) data);
        printf("WM_CREATE msg: '%s'\n", data->msg);
		return 0;
	case WM_PAINT:
		hdc = BeginPaint(hwnd, &ps);
        data = (MainWindowData *) GetWindowLongPtr(hwnd, GWLP_USERDATA);
        TextOutA(hdc, 20,20, data->msg, strlen(data->msg));
		EndPaint(hwnd, &ps);
		return 0;
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
    case WM_USER+1:
        printf("MainProc() received user message\n");
        return 101;
	}
	return DefWindowProc(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE hprev, LPSTR cmd, int nCmdShow) {
	WNDCLASSEX wc;
    HWND hwnd;
    MSG msg;
    int listenfd;
    int z;
    WSADATA wsa;

    if (WSAStartup(MAKEWORD(2,2), &wsa) != 0) {
        fprintf(stderr, "WSAStartup() err: %d\n", WSAGetLastError());
        return 1;
    }

    listenfd = OpenTcpSocket(TRACKER_HOST, TRACKER_PORT);
    if (listenfd == -1) {
        return 1;
    }
    printf("listenfd: %d\n", listenfd);

	wc.cbSize = sizeof(WNDCLASSEX);
	wc.style = CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = MainProc;
	wc.cbClsExtra = 0;
	wc.cbWndExtra = 0;

	wc.hInstance = hinst;
	wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
	wc.hIconSm = LoadIcon(NULL, IDI_APPLICATION);
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
	wc.lpszMenuName = NULL;
	wc.lpszClassName = L"MainClass";

	RegisterClassExW(&wc);

    MainWindowData data = {"WinMain hello"};

	hwnd = CreateWindowEx(
		0,
		L"MainClass",
		L"VSWin Window",
		WS_OVERLAPPEDWINDOW | WS_VISIBLE,
		0, 0,
		400, 400,
		NULL,
		NULL,
		hinst,
		&data
	);

    pthread_t thread_wait_tcp;
    pthread_create(&thread_wait_tcp, NULL, THREAD_wait_for_tcp_messages, (void *)hwnd);

	while (GetMessage(&msg, NULL, 0, 0)) {
		TranslateMessage(&msg);
		DispatchMessage(&msg);
	}

    pthread_join(thread_wait_tcp, NULL);
	return 0;
}

void* THREAD_wait_for_tcp_messages(void *data) {
    HWND hwnd = (HWND) data;

    printf("start thread\n");
    i32 z = SendMessage(hwnd, WM_USER+1, 0, 0);
    printf("THREAD: send message returned: %d\n", z);
    Sleep(5000);
    printf("end thread\n");
}

