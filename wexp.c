#include <stdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <limits.h>
#include <assert.h>
#include <ctype.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>

#include "resource.h"
#include "clib.h"

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
LRESULT SearchEditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR uIDSubclass, DWORD_PTR dwRefData);
INT_PTR CalRangeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
INT_PTR CustomRangeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

#define LPCREATEPARAMS(lparam) ((CREATESTRUCT *)lparam)->lpCreateParams
#define SetWindowUserData(hwnd, p) SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR) p)
#define GetWindowUserData(hwnd) GetWindowLongPtr(hwnd, GWLP_USERDATA)

typedef struct {
    time_t date;
    String desc;
    float amt;
    String cat;
} Expense;

typedef struct {
    short month, day, year;
} Date;

#define RANGE_YEAR 1
#define RANGE_MONTH 2
#define RANGE_CUSTOM 3

typedef struct {
    short rangetype;
    Date date1;
    Date date2;
} TimeSpan;

typedef struct {
    Array expenses;
    TimeSpan ts;
} Data;

void printLastError() {
    LPWSTR buf;
    DWORD err = GetLastError();

    int z = FormatMessage(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                          NULL, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                          (LPTSTR) &buf, 0, NULL);
    if (z != 0) {
        MessageBox(NULL, (LPCTSTR) buf, L"Error", MB_OK);
    }
    LocalFree(buf);
}

// Convert UTF-8 str to wchar str 
wchar_t *WStringFromUTF8(Arena *arena, char *src) {
    // Allocate space for wstr
    int wstr_len = MultiByteToWideChar(CP_UTF8, 0, src, -1, NULL, 0);
    assert(wstr_len >= 0);
    wchar_t *wstr = ArenaAlloc(arena, wstr_len*sizeof(wchar_t));

    // Convert src to wstr
    MultiByteToWideChar(CP_UTF8, 0, src, -1, wstr, wstr_len);
    return wstr;
}

// Convert wchar str to UTF-8 str
char *UTF8StrFromWString(Arena *arena, wchar_t *src) {
    // Allocate space for cstr
    int slen = WideCharToMultiByte(CP_UTF8, WC_NO_BEST_FIT_CHARS | WC_COMPOSITECHECK | WC_DEFAULTCHAR,
                                   src, -1, NULL, 0, NULL, NULL);
    assert(slen >= 0);
    char *cstr = ArenaAlloc(arena, slen);

    // Convert src to cstr
    int z = WideCharToMultiByte(CP_UTF8, WC_NO_BEST_FIT_CHARS | WC_COMPOSITECHECK | WC_DEFAULTCHAR,
                                src, -1, cstr, slen, NULL, NULL);
    assert(z == slen);
    return cstr;
}

void getExpenseFilename(String *retFilename) {
    char defaultFilename[] = "expenses";

    char *path = getenv("EXPFILE");
    if (path && strlen(path) > 0) {
        StringAssign(retFilename, path);
        return;
    }

    path = getenv("USERPROFILE");
    if (path && strlen(path) > 0) {
        StringAssignFormat(retFilename, "%s\\%s", path, defaultFilename);
        return;
    }

    char *homedrive = getenv("HOMEDRIVE");
    char *homepath = getenv("HOMEPATH");
    if (homedrive && homepath) {
        StringAssignFormat(retFilename, "%s%s\\%s", homedrive, homepath, defaultFilename);
        return;
    }

    // Can't determine home directory, so just use current directory
    StringAssign(retFilename, defaultFilename);
}

// Make sure file exists. Create empty file if it doesn't exist.
void touch_file(char *file) {
    struct stat st;
    if (stat(file, &st) == -1) {
        FILE *f = fopen(file, "a");
        if (f == NULL) {
            fprintf(stderr, "Error creating file %s: %s\n", file, strerror(errno));
            return;
        }
        fclose(f);
        fprintf(stderr, "File created: %s\n", file);
    }
}

// Remoe trailing \n, \r chars.
void chomp(char *buf) {
    int buf_len = strlen(buf);
    for (int i=buf_len-1; i >= 0; i--) {
        if (buf[i] != '\n' && buf[i] != '\r')
            break;
        buf[i] = 0;
    }
}

time_t isodate_to_time(Arena scratch, String isodate) {
    Array dateparts = StringSplit(&scratch, isodate, "-");
    if (dateparts.len != 3)
        return 0;

    String *syear = ArrayItem(dateparts, 0);
    String *smonth = ArrayItem(dateparts, 1);
    String *sday = ArrayItem(dateparts, 2);
    int year = atoi(CSTRP(syear));
    int month = atoi(CSTRP(smonth));
    int day = atoi(CSTRP(sday));
    if (year == 0 || month == 0 || day == 0)
        return 0;

    struct tm tm = {0};
    tm.tm_year = year - 1900;
    tm.tm_mon = month-1;
    tm.tm_mday = day;
    time_t retdate = mktime(&tm);
    if (retdate == -1) {
        fprintf(stderr, "mktime() %d,%d,%d: %s\n", year, month, day, strerror(errno));
        return 0;
    }

    return retdate;
}

void readExpenses(Arena scratch, Array *expenses, TimeSpan ts) {
    String expfile = StringNew0(&scratch);
    getExpenseFilename(&expfile);

    touch_file(CSTR(expfile));

    FILE *f = fopen(CSTR(expfile), "r");
    if (f == NULL) {
        fprintf(stderr, "Error opening %s: %s\n", CSTR(expfile), strerror(errno));
        return;
    }

    time_t startdt, enddt;
    if (ts.rangetype == RANGE_MONTH) {
        startdt = date_from_cal(ts.date1.year, ts.date1.month, 1);
        enddt = date_next_month(startdt);
    } else if (ts.rangetype == RANGE_YEAR) {
        startdt = date_from_cal(ts.date1.year, 1, 1);
        enddt = date_from_cal(ts.date1.year+1, 1, 1);
    } else if (ts.rangetype == RANGE_CUSTOM) {
        startdt = date_from_cal(ts.date1.year, ts.date1.month, ts.date1.day);
        enddt = date_next_day(date_from_cal(ts.date2.year, ts.date2.month, ts.date2.day));
    }

    ArrayClearResetArena(expenses);
    char buf[1024];
    while (fgets(buf, sizeof(buf), f)) {
        Arena scratch2 = scratch;

        chomp(buf);
        if (strlen(buf) == 0)
            continue;

        String expline = StringNew(&scratch2, buf);
        Array ss = StringSplit(&scratch2, expline, "; ");
        if (ss.len < 5)
            continue;

        String *sdate = ArrayItem(ss, 0);
        String *stime = ArrayItem(ss, 1);
        String *desc = ArrayItem(ss, 2);
        String *amt = ArrayItem(ss, 3);
        String *cat = ArrayItem(ss, 4);

        time_t expdt = isodate_to_time(scratch2, *sdate);
        if (expdt < startdt)
            continue;
        if (expdt >= enddt)
            break;

        Expense exp;
        exp.date = expdt;
        exp.desc = StringDup(expenses->arena, *desc);
        exp.amt = atof(CSTRP(amt));
        exp.cat = StringDup(expenses->arena, *cat);
        ArrayAppend(expenses, &exp);
    }

    fclose(f);
}

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE hprev, LPSTR cmd, int nCmdShow) {
    INITCOMMONCONTROLSEX icex = {0};
    icex.dwSize = sizeof(INITCOMMONCONTROLSEX);
    icex.dwICC = ICC_LISTVIEW_CLASSES;
//    icex.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES;
//    icex.dwICC = 0;
    if (!InitCommonControlsEx(&icex)) return 1;

    WNDCLASSEX wc = {0};
	wc.cbSize = sizeof(WNDCLASSEX);
	wc.style = CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = WndProc;
	wc.hInstance = hinst;
	wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
	wc.hIconSm = LoadIcon(NULL, IDI_APPLICATION);
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.hbrBackground = (HBRUSH) GetStockObject(WHITE_BRUSH);
	wc.lpszMenuName = MAKEINTRESOURCE(IDR_MENU);
	wc.lpszClassName = L"MainClass";

	RegisterClassExW(&wc);

    DECLARE_ARENA(scratch, 2048);
    DECLARE_ARENA(expensesArena, 1024*1024);

    String expfile = StringNew0(&scratch);
    getExpenseFilename(&expfile);
    printf("Expense filename: '%s'\n", CSTR(expfile));

    Data data = {0};
    data.expenses = ArrayNew(&expensesArena, 5000, sizeof(Expense));
    data.ts.rangetype = RANGE_MONTH;
    date_to_cal(date_today(), &data.ts.date1.year, &data.ts.date1.month, &data.ts.date1.day);

    HWND hwnd = CreateWindow(
        L"MainClass", L"ExpWin",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        0,0, 400,400, NULL, NULL, hinst, &data
    );

    HACCEL haccel = LoadAccelerators(hinst, MAKEINTRESOURCE(IDR_ACCEL1));

    MSG msg;
	while (GetMessage(&msg, NULL, 0, 0)) {
        if (!TranslateAccelerator(hwnd, haccel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
	}

	return 0;
}

LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    DECLARE_ARENA(scratch, 4096);

    if (msg == WM_CREATE)
        SetWindowUserData(hwnd, LPCREATEPARAMS(lp));
    Data *data = (Data *) GetWindowUserData(hwnd);
    if (data == NULL)
        return DefWindowProc(hwnd, msg, wp, lp);

    if (msg == WM_CREATE) {
        HINSTANCE hinst = ((CREATESTRUCT *) lp)->hInstance;

        HWND h = CreateWindow(
            L"EDIT", NULL,
            WS_BORDER | WS_CHILD | WS_VISIBLE,
            //WS_CHILD | WS_VISIBLE,
            0,0,0,0,
            hwnd, (HMENU) IDC_SEARCH, hinst, NULL
        );
        SetWindowSubclass(h, SearchEditProc, 0, 0);

        CreateWindow(
            L"BUTTON", L"Clear",
            WS_CHILD | WS_VISIBLE,
            0,0,0,0, 
            hwnd, (HMENU) IDC_CLEAR, hinst, NULL
        );

        h = CreateWindow(
            WC_LISTVIEW, L"",
            WS_BORDER | WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            //WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            0,0,0,0,
            hwnd, (HMENU) IDC_LISTVIEW, hinst, NULL
        );
        DWORD fstyle = LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER;
        SendMessage(h, LVM_SETEXTENDEDLISTVIEWSTYLE, fstyle, fstyle);

        LVCOLUMN col = {0};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;

        col.iSubItem = 0;
        col.pszText = L"Date";
        col.cx = 50;
        col.fmt = LVCFMT_LEFT;
        SendMessage(h, LVM_INSERTCOLUMN, 0, (LPARAM) &col);

        col.iSubItem = 1;
        col.pszText = L"Description";
        col.cx = 150;
        col.fmt = LVCFMT_LEFT;
        SendMessage(h, LVM_INSERTCOLUMN, 1, (LPARAM) &col);

        col.iSubItem = 2;
        col.pszText = L"Amount";
        col.cx = 75;
        col.fmt = LVCFMT_RIGHT;
        SendMessage(h, LVM_INSERTCOLUMN, 2, (LPARAM) &col);

        col.iSubItem = 3;
        col.pszText = L"Category";
        col.cx = 75;
        col.fmt = LVCFMT_LEFT;
        SendMessage(h, LVM_INSERTCOLUMN, 3, (LPARAM) &col);

        h = CreateWindow(
            L"STATIC", L"Static control",
            WS_CHILD | WS_VISIBLE,
            0,0,0,0,
            hwnd, (HMENU) IDC_LISTVIEW_CAPTION, hinst, NULL
        );

        SendMessage(hwnd, WM_USER_REFRESH, 0, 0);
        SetFocus(GetDlgItem(hwnd, IDC_LISTVIEW));

        return 0;

    } else if (msg == WM_SIZE) {
        HWND h;
        RECT winrc;
        GetClientRect(hwnd, &winrc);

        int x = 0, y = 0;
        int xmargin = 5;
        int ymargin = 5;
        int xgap = 5;
        int ygap = 5;

        RECT contentrc = winrc;
        contentrc.left = xmargin;
        contentrc.top = ymargin;
        contentrc.right -= xmargin*2;
        contentrc.bottom -= ymargin*2;
        int contentwidth = contentrc.right - contentrc.left;
        int contentheight = contentrc.bottom - contentrc.top;

        x = contentrc.left;
        y = contentrc.top;

        // Get Clear button size
        h = GetDlgItem(hwnd, IDC_CLEAR);
        SIZE clearbtnSize = {0};
        SendMessage(h, BCM_GETIDEALSIZE, 0, (LPARAM) &clearbtnSize);
        clearbtnSize.cx += 4;

        // Search edit
        h = GetDlgItem(hwnd, IDC_SEARCH);
        SIZE searcheditSize = {contentwidth-clearbtnSize.cx, clearbtnSize.cy};
        MoveWindow(h, x,y, searcheditSize.cx, searcheditSize.cy, TRUE);
        x += searcheditSize.cx;

        // Clear button
        h = GetDlgItem(hwnd, IDC_CLEAR);
        MoveWindow(h, x,y, clearbtnSize.cx,clearbtnSize.cy, TRUE);

        x = contentrc.left;
        y += clearbtnSize.cy + ygap;

        // Caption
        int captionHeight = 20;
        h = GetDlgItem(hwnd, IDC_LISTVIEW_CAPTION);
        MoveWindow(h, x,contentrc.bottom-captionHeight, contentwidth,captionHeight, TRUE);

        // Listview
        h = GetDlgItem(hwnd, IDC_LISTVIEW);
        MoveWindow(h, x,y, contentwidth,contentheight-y-captionHeight, TRUE);

    } else if (msg == WM_USER_REFRESH) {
        // Display current timespan (Ex. "December 2026", "2026")
        HWND h = GetDlgItem(hwnd, IDC_LISTVIEW_CAPTION);
        char buf[1024];
        TimeSpan ts = data->ts;
        time_t t1 = date_from_cal(ts.date1.year, ts.date1.month, ts.date1.day);
        if (ts.rangetype == RANGE_MONTH)
            date_strftime(t1, "%B %Y Expenses", buf, sizeof(buf));
        else if (ts.rangetype == RANGE_YEAR)
            date_strftime(t1, "%Y Expenses", buf, sizeof(buf));
        SetWindowText(h, WStringFromUTF8(&scratch, buf));

        h = GetDlgItem(hwnd, IDC_SEARCH);
        wchar_t wbuf[512];
        GetWindowText(h, wbuf, countof(wbuf));
        char *searchstr = UTF8StrFromWString(&scratch, wbuf);
        int searchstr_len = strlen(searchstr);

        h = GetDlgItem(hwnd, IDC_LISTVIEW);
        SendMessage(h, LVM_DELETEALLITEMS, 0, 0);

        readExpenses(scratch, &data->expenses, data->ts);
        Expense *expenses = (Expense *) data->expenses.items;
        int iItem = 0;
        for (int i=0; i < data->expenses.len; i++) {
            Arena scratch2 = scratch;
            Expense exp = expenses[i];

            // Filter out expenses not matching searchstr
            if (searchstr_len > 0 &&
                StringSearchIgnoreCase(exp.desc, 0, searchstr) == -1 && 
                StringSearchIgnoreCase(exp.cat, 0, searchstr) == -1) {
                continue;
            }

            char bufdate[32];
            struct tm tm;
            localtime_s(&tm, &exp.date);
            strftime(bufdate, sizeof(bufdate), "%F", &tm);

            LVITEM item = {0};
            item.mask = LVIF_TEXT;
            item.iItem = iItem; 
            item.iSubItem = 0;
            item.pszText = WStringFromUTF8(&scratch2, bufdate);
            SendMessage(h, LVM_INSERTITEM, 0, (LPARAM) &item);

            item.iSubItem = 1;
            item.pszText = WStringFromUTF8(&scratch2, CSTR(exp.desc));
            SendMessage(h, LVM_SETITEMTEXT, iItem, (LPARAM) &item);

            item.iSubItem = 2;
            String samt = StringFormat(&scratch2, "%.2f", exp.amt);
            item.pszText = WStringFromUTF8(&scratch2, CSTR(samt));
            SendMessage(h, LVM_SETITEMTEXT, iItem, (LPARAM) &item);

            item.iSubItem = 3;
            item.pszText = WStringFromUTF8(&scratch2, CSTR(exp.cat));
            SendMessage(h, LVM_SETITEMTEXT, iItem, (LPARAM) &item);

            iItem++;
        }

        if (data->expenses.len > 0) {
            SendMessage(h, LVM_SETCOLUMNWIDTH, 0, LVSCW_AUTOSIZE);
            SendMessage(h, LVM_SETCOLUMNWIDTH, 2, LVSCW_AUTOSIZE);
            SendMessage(h, LVM_SETCOLUMNWIDTH, 3, LVSCW_AUTOSIZE_USEHEADER);
        } else {
//            SendMessage(h, LVM_SETCOLUMNWIDTH, 0, LVSCW_AUTOSIZE_USEHEADER);
//            SendMessage(h, LVM_SETCOLUMNWIDTH, 2, LVSCW_AUTOSIZE_USEHEADER);
//            SendMessage(h, LVM_SETCOLUMNWIDTH, 3, LVSCW_AUTOSIZE_USEHEADER);
        }

        // Select first row
        LVITEM lvi = {0};
        lvi.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
        lvi.state = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessage(h, LVM_SETITEMSTATE, 0, (LPARAM) &lvi);

        return 0;

    } else if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hwnd, &ps);
		EndPaint(hwnd, &ps);
		return 0;

    } else if (msg == WM_DESTROY) {
        KillTimer(hwnd, IDT_SEARCH);
		PostQuitMessage(0);
		return 0;

    } else if (msg == WM_COMMAND) {
        if (LOWORD(wp) == IDM_EXIT) {
            PostQuitMessage(0);

        } else if (LOWORD(wp) == IDM_CALRANGE || LOWORD(wp) == ID_ACC_SETRANGE) {
            int ret = DialogBoxParam(GetModuleHandle(NULL), MAKEINTRESOURCE(IDD_CALRANGE), hwnd, CalRangeProc, (LPARAM) &data->ts);
            if (ret == IDOK) {
                SendMessage(hwnd, WM_USER_REFRESH, 0, 0);
                SetWindowText(GetDlgItem(hwnd, IDC_SEARCH), L"");
            }
            SetFocus(GetDlgItem(hwnd, IDC_LISTVIEW));

        } else if (LOWORD(wp) == IDM_CUSTOMRANGE) {
            int ret = DialogBoxParam(GetModuleHandle(NULL), MAKEINTRESOURCE(IDD_CUSTOMRANGE), hwnd, CustomRangeProc, (LPARAM) &data->ts);
            if (ret == IDOK) {
                SendMessage(hwnd, WM_USER_REFRESH, 0, 0);
                SetWindowText(GetDlgItem(hwnd, IDC_SEARCH), L"");
            }
            SetFocus(GetDlgItem(hwnd, IDC_LISTVIEW));

        } else if (LOWORD(wp) == ID_ACC_SEARCH) {
            HWND h = GetDlgItem(hwnd, IDC_SEARCH);
            SetFocus(h);
            SendMessage(h, EM_SETSEL, 0, -1);

        } else if (LOWORD(wp) == IDC_CLEAR || LOWORD(wp) == ID_ACC_CLEAR) {
            HWND h = GetDlgItem(hwnd, IDC_SEARCH);
            if (SendMessage(h, WM_GETTEXTLENGTH, 0, 0) > 0) {
                SendMessage(h, WM_SETTEXT, 0, (LPARAM) L"");
                SetFocus(h);
            }

        } else if (LOWORD(wp) == IDC_SEARCH && HIWORD(wp) == EN_CHANGE) {
            // Incremental search: wait nWaitMS ms before doing the search to minimize search/redraws.
            int nWaitMS = 250;
            KillTimer(hwnd, IDT_SEARCH);
            SetTimer(hwnd, IDT_SEARCH, nWaitMS, NULL);

        }
        return 0;

    } else if (msg == WM_TIMER) {
        if (wp == IDT_SEARCH) {
            KillTimer(hwnd, IDT_SEARCH);
            SendMessage(hwnd, WM_USER_REFRESH, 0, 0);
        }
        return 0;

    } else if (msg == WM_NOTIFY) {
        if (wp == IDC_SEARCH) {
            LPNMHDR nmh = (LPNMHDR) lp;
            // Set focus to expenses listview when ENTER or ESC pressed on search
            if (nmh->code == USER_EN_RETURN || nmh->code == USER_EN_ESCAPE) {
                SetFocus(GetDlgItem(hwnd, IDC_LISTVIEW));
            }
            return 0;

        }
    }

	return DefWindowProc(hwnd, msg, wp, lp);
}

// Search edit control subclassed event handler
LRESULT SearchEditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR uIDSubclass, DWORD_PTR dwRefData) {
    // Notify parent window when RETURN key pressed
    if (msg == WM_KEYUP) {
        if (wp == VK_RETURN) {
            NMHDR nmh;
            nmh.code = USER_EN_RETURN;
            nmh.idFrom = GetDlgCtrlID(hwnd);
            nmh.hwndFrom = hwnd;
            SendMessage(GetParent(hwnd), WM_NOTIFY, nmh.idFrom, (LPARAM) &nmh);
            return 0;

        } else if (wp == VK_ESCAPE) {
            NMHDR nmh;
            nmh.code = USER_EN_ESCAPE;
            nmh.idFrom = GetDlgCtrlID(hwnd);
            nmh.hwndFrom = hwnd;
            SendMessage(GetParent(hwnd), WM_NOTIFY, nmh.idFrom, (LPARAM) &nmh);
            return 0;

        }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

INT_PTR CalRangeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    DECLARE_ARENA(scratch, 4096);

    if (msg == WM_INITDIALOG)
        SetWindowUserData(hwnd, lp);
    TimeSpan *ts = (TimeSpan *) GetWindowUserData(hwnd);
    if (ts == NULL)
        return FALSE;

    if (msg == WM_INITDIALOG) {
        HWND hspin = GetDlgItem(hwnd, IDC_YEARSPIN);
        SendMessage(hspin, UDM_SETRANGE, 0, (LPARAM) ((1900 << 16) + 2050)); // 1900 - 2050 spin range

        HWND h = GetDlgItem(hwnd, IDC_YEAR);
        String syear = StringFormat(&scratch, "%d", ts->date1.year);
        SendMessage(h, WM_SETTEXT, 0, (LPARAM) WStringFromUTF8(&scratch, CSTR(syear)));

        h = GetDlgItem(hwnd, IDC_MONTH);
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"January");
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"February");
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"March");
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"April");
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"May");
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"June");
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"July");
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"August");
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"September");
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"October");
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"November");
        SendMessage(h, CB_ADDSTRING, 0, (LPARAM) L"December");
        SendMessage(h, CB_SETCURSEL, ts->date1.month-1, 0);

        h = GetDlgItem(hwnd, IDC_ENTIREYEAR);
        if (ts->rangetype == RANGE_YEAR)
            SendMessage(h, BM_SETCHECK, BST_CHECKED, 0);

        return TRUE;

    } else if (msg == WM_COMMAND) {
        if (LOWORD(wp) == IDC_ENTIREYEAR) {
            HWND h = GetDlgItem(hwnd, IDC_ENTIREYEAR);
            if (SendMessage(h, BM_GETCHECK, 0, 0) == BST_CHECKED)
                EnableWindow(GetDlgItem(hwnd, IDC_MONTH), FALSE);
            else
                EnableWindow(GetDlgItem(hwnd, IDC_MONTH), TRUE);
            return TRUE;

        } else if (LOWORD(wp) == IDOK) {
            HWND h = GetDlgItem(hwnd, IDC_YEAR);
            int yearlen = GetWindowTextLength(h) + 1;
            wchar_t *wyear = ArenaAlloc(&scratch, yearlen * sizeof(wchar_t));
            GetWindowText(h, wyear, yearlen);
            int year = _wtoi(wyear);
            if (year == 0) {
                MessageBox(hwnd, WStringFromUTF8(&scratch, "Please enter a valid year"), L"Error", MB_ICONERROR);
                return TRUE;
            }

            h = GetDlgItem(hwnd, IDC_MONTH);
            int monthsel = SendMessage(h, CB_GETCURSEL, 0, 0);
            if (monthsel < 0 || monthsel >= 12)
                monthsel = ts->date1.month-1;

            ts->date1.year = year;
            ts->date1.month = monthsel+1;

            h = GetDlgItem(hwnd, IDC_ENTIREYEAR);
            if (SendMessage(h, BM_GETCHECK, 0, 0) == BST_CHECKED)
                ts->rangetype = RANGE_YEAR;
            else
                ts->rangetype = RANGE_MONTH;

            EndDialog(hwnd, IDOK);
            return TRUE;
        } else if (LOWORD(wp) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }

    return FALSE;
}

INT_PTR CustomRangeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    DECLARE_ARENA(scratch, 4096);

    if (msg == WM_INITDIALOG)
        SetWindowUserData(hwnd, lp);
    TimeSpan *ts = (TimeSpan *) GetWindowUserData(hwnd);
    if (ts == NULL)
        return FALSE;

    if (msg == WM_INITDIALOG) {
        SYSTEMTIME stStart = {0};
        SYSTEMTIME stEnd = {0};
        if (ts->rangetype == RANGE_YEAR) {
            stStart.wYear = ts->date1.year;
            stStart.wMonth = 1;
            stStart.wDay = 1;
            stEnd.wYear = ts->date1.year;
            stStart.wMonth = 12;
            stStart.wDay = 31;
        } else if (ts->rangetype == RANGE_MONTH) {
            stStart.wYear = ts->date1.year;
            stStart.wMonth = ts->date1.month;
            stStart.wDay = 1;
            stEnd.wYear = ts->date1.year;
            stEnd.wMonth = ts->date1.month;
            stEnd.wDay = 30; //$$ todo get last day of month
        } else {
            stStart.wYear = ts->date1.year; 
            stStart.wMonth = ts->date1.month;
            stStart.wDay = ts->date1.day;
            stEnd.wYear = ts->date2.year; 
            stEnd.wMonth = ts->date2.month;
            stEnd.wDay = ts->date2.day;
        }

        HWND h = GetDlgItem(hwnd, IDC_STARTDATE);
        SendMessage(h, DTM_SETSYSTEMTIME, GDT_VALID, (LPARAM) &stStart);
        h = GetDlgItem(hwnd, IDC_ENDDATE);
        SendMessage(h, DTM_SETSYSTEMTIME, GDT_VALID, (LPARAM) &stEnd);
        return TRUE;

    } else if (msg == WM_COMMAND) {
        if (LOWORD(wp) == IDOK) {
            SYSTEMTIME stStart = {0};
            SYSTEMTIME stEnd = {0};

            HWND h = GetDlgItem(hwnd, IDC_STARTDATE);
            SendMessage(h, DTM_GETSYSTEMTIME, 0, (LPARAM) &stStart);
            h = GetDlgItem(hwnd, IDC_ENDDATE);
            SendMessage(h, DTM_GETSYSTEMTIME, 0, (LPARAM) &stEnd);

            ts->rangetype = RANGE_CUSTOM;
            ts->date1.year = stStart.wYear;
            ts->date1.month = stStart.wMonth;
            ts->date1.day = stStart.wDay;
            ts->date2.year = stEnd.wYear;
            ts->date2.month = stEnd.wMonth;
            ts->date2.day = stEnd.wDay;

            EndDialog(hwnd, IDOK);
            return TRUE;
        } else if (LOWORD(wp) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }

    return FALSE;
}

