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

LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
INT_PTR CALLBACK TimeSpanDlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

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
    assert(wstr_len > 0);
    wchar_t *wstr = ArenaAlloc(arena, wstr_len*sizeof(wchar_t));

    // Convert src to wstr
    MultiByteToWideChar(CP_UTF8, 0, src, -1, wstr, wstr_len);
    return wstr;
}

// Convert wchar str to UTF-8 str
char *UTF8StrFromWString(Arena *arena, wchar_t *wstr) {
    int slen = WideCharToMultiByte(CP_UTF8, WC_NO_BEST_FIT_CHARS | WC_COMPOSITECHECK | WC_DEFAULTCHAR,
                                   wstr, -1, NULL, 0, NULL, NULL);
    assert(slen != ERROR_INVALID_PARAMETER);
    assert(slen != ERROR_INVALID_FLAGS);
    assert(slen != ERROR_NO_UNICODE_TRANSLATION);
    char *buf = ArenaAlloc(arena, slen);

    int z = WideCharToMultiByte(CP_UTF8, WC_NO_BEST_FIT_CHARS | WC_COMPOSITECHECK | WC_DEFAULTCHAR,
                                wstr, -1, buf, slen, NULL, NULL);
    assert(z == slen);
    return buf;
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
	wc.lpfnWndProc = MainProc;
	wc.hInstance = hinst;
	wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
	wc.hIconSm = LoadIcon(NULL, IDI_APPLICATION);
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.hbrBackground = (HBRUSH) GetStockObject(WHITE_BRUSH);
	wc.lpszMenuName = MAKEINTRESOURCE(IDR_MAIN_MENU);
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

    HWND hwnd = CreateWindow(L"MainClass", L"ExpWin",
                             WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                             0,0, 400,400,
                             NULL, NULL, hinst, &data);

    MSG msg;
	while (GetMessage(&msg, NULL, 0, 0)) {
		TranslateMessage(&msg);
		DispatchMessage(&msg);
	}

	return 0;
}

LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    DECLARE_ARENA(scratch, 4096);

    if (msg == WM_CREATE)
        SetWindowUserData(hwnd, LPCREATEPARAMS(lp));
    Data *data = (Data *) GetWindowUserData(hwnd);
    if (data == NULL)
        return DefWindowProc(hwnd, msg, wp, lp);

    if (msg == WM_CREATE) {
        HINSTANCE hinst = ((CREATESTRUCT *) lp)->hInstance;

        HWND h = CreateWindow(L"EDIT", NULL,
                                    WS_BORDER | WS_CHILD | WS_VISIBLE,
                                    //WS_CHILD | WS_VISIBLE,
                                    0,0,0,0,
                                    hwnd, (HMENU) IDC_EXPENSES_SEARCH, hinst, NULL);
        SetFocus(h);

        CreateWindow(L"BUTTON", L"Clear", WS_CHILD | WS_VISIBLE,
                                   0,0,0,0, 
                                   hwnd, (HMENU) IDC_EXPENSES_SEARCHCLEAR, hinst, NULL);

        h = CreateWindow(WC_LISTVIEW, L"",
                                WS_BORDER | WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                                //WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                                0,0,0,0,
                                hwnd, (HMENU) IDC_EXPENSES_VIEW, hinst, NULL);
        DWORD fstyle = LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER;
        SendMessage(h, LVM_SETEXTENDEDLISTVIEWSTYLE, fstyle, fstyle);

        LVCOLUMN col = {0};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT;

        col.iSubItem = 0;
        col.pszText = L"Date";
        col.cx = 100;
        col.fmt = LVCFMT_LEFT;
        SendMessage(h, LVM_INSERTCOLUMN, 0, (LPARAM) &col);

        col.iSubItem = 1;
        col.pszText = L"Description";
        col.cx = 150;
        col.fmt = LVCFMT_LEFT;
        SendMessage(h, LVM_INSERTCOLUMN, 1, (LPARAM) &col);

        col.iSubItem = 2;
        col.pszText = L"Amount";
        col.cx = 100;
        col.fmt = LVCFMT_RIGHT;
        SendMessage(h, LVM_INSERTCOLUMN, 2, (LPARAM) &col);

        col.iSubItem = 3;
        col.pszText = L"Category";
        col.cx = 150;
        col.fmt = LVCFMT_LEFT;
        SendMessage(h, LVM_INSERTCOLUMN, 3, (LPARAM) &col);

        SendMessage(hwnd, WM_USER_REFRESH, 0, 0);

        RegisterHotKey(hwnd, 2, MOD_CONTROL, 0x4B); // CTRL-K
        RegisterHotKey(hwnd, 1, MOD_CONTROL, 0x54); // CTRL-T
        return 0;

    } else if (msg == WM_SIZE) {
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
        HWND h = GetDlgItem(hwnd, IDC_EXPENSES_SEARCHCLEAR);
        SIZE clearbtnSize = {0};
        SendMessage(h, BCM_GETIDEALSIZE, 0, (LPARAM) &clearbtnSize);
        clearbtnSize.cx += 4;

        // Search edit
        h = GetDlgItem(hwnd, IDC_EXPENSES_SEARCH);
        SIZE searcheditSize = {contentwidth-clearbtnSize.cx, clearbtnSize.cy};
        MoveWindow(h, x,y, searcheditSize.cx, searcheditSize.cy, TRUE);
        x += searcheditSize.cx;

        // Clear button
        h = GetDlgItem(hwnd, IDC_EXPENSES_SEARCHCLEAR);
        MoveWindow(h, x,y, clearbtnSize.cx,clearbtnSize.cy, TRUE);

        x = contentrc.left;
        y += clearbtnSize.cy + ygap;

        // Listview
        h = GetDlgItem(hwnd, IDC_EXPENSES_VIEW);
        MoveWindow(h, x,y, contentwidth,contentheight-y, TRUE);
        SendMessage(h, LVM_SETCOLUMNWIDTH, 0, LVSCW_AUTOSIZE);
        SendMessage(h, LVM_SETCOLUMNWIDTH, 2, LVSCW_AUTOSIZE);
        SendMessage(h, LVM_SETCOLUMNWIDTH, 3, LVSCW_AUTOSIZE_USEHEADER);

    } else if (msg == WM_USER_REFRESH) {
        HWND h = GetDlgItem(hwnd, IDC_EXPENSES_SEARCH);
        wchar_t wbuf[512];
        GetWindowText(h, wbuf, countof(wbuf));
        char *searchstr = UTF8StrFromWString(&scratch, wbuf);
        int searchstr_len = strlen(searchstr);

        h = GetDlgItem(hwnd, IDC_EXPENSES_VIEW);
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
        return 0;

    } else if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hwnd, &ps);
		EndPaint(hwnd, &ps);
		return 0;

    } else if (msg == WM_DESTROY) {
		PostQuitMessage(0);
		return 0;

    } else if (msg == WM_COMMAND) {
        if (LOWORD(wp) == ID_FILE_EXIT) {
            PostQuitMessage(0);

        } else if (LOWORD(wp) == ID_VIEW_SELECTTIMESPAN) {
            int ret = DialogBoxParam(GetModuleHandle(NULL), MAKEINTRESOURCE(IDD_SELECTTIMESPAN), hwnd, TimeSpanDlgProc, (LPARAM) &data->ts);
            if (ret == IDOK) {
                SendMessage(hwnd, WM_USER_REFRESH, 0, 0);
            }

        } else if (LOWORD(wp) == IDC_EXPENSES_SEARCH && HIWORD(wp) == EN_CHANGE) {
            // Typing in Search box
            SendMessage(hwnd, WM_USER_REFRESH, 0, 0);
        }
        return 0;

    } else if (msg == WM_HOTKEY) {
        // CTRL-K
        if (LOWORD(lp) == MOD_CONTROL && HIWORD(lp) == 0x4B) {
            SetFocus(GetDlgItem(hwnd, IDC_EXPENSES_SEARCH));
        // CTRL-T
        } else if (LOWORD(lp) == MOD_CONTROL && HIWORD(lp) == 0x54) {
            SendMessage(hwnd, WM_COMMAND, MAKEWORD(ID_VIEW_SELECTTIMESPAN, 0), 0);
        }
        return 0;

    }
	return DefWindowProc(hwnd, msg, wp, lp);
}

INT_PTR CALLBACK TimeSpanDlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    DECLARE_ARENA(scratch, 4096);

    if (msg == WM_INITDIALOG)
        SetWindowUserData(hwnd, lp);
    TimeSpan *ts = (TimeSpan *) GetWindowUserData(hwnd);
    if (ts == NULL)
        return FALSE;

    if (msg == WM_INITDIALOG) {
        HWND hspin = GetDlgItem(hwnd, IDC_YEARSPIN);
        SendMessage(hspin, UDM_SETRANGE, 0, (LPARAM) ((1900 << 16) + 2050)); // 1900 - 2050 spin range

        HWND hyearedit = GetDlgItem(hwnd, IDC_YEAREDIT);
        String syear = StringFormat(&scratch, "%d", ts->date1.year);
        SendMessage(hyearedit, WM_SETTEXT, 0, (LPARAM) WStringFromUTF8(&scratch, CSTR(syear)));

        HWND hmonthcb = GetDlgItem(hwnd, IDC_MONTHCB);
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"January");
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"February");
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"March");
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"April");
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"May");
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"June");
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"July");
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"August");
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"September");
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"October");
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"November");
        SendMessage(hmonthcb, CB_ADDSTRING, 0, (LPARAM) L"December");
        SendMessage(hmonthcb, CB_SETCURSEL, ts->date1.month-1, 0);

        if (ts->rangetype == RANGE_MONTH) {
            HWND hrb = GetDlgItem(hwnd, IDC_TIMESPAN_MONTH);
            SendMessage(hrb, BM_SETCHECK, BST_CHECKED, 0);
            EnableWindow(hmonthcb, TRUE);
            EnableWindow(hyearedit, TRUE);

        } else if (ts->rangetype == RANGE_YEAR) {
            HWND hrb = GetDlgItem(hwnd, IDC_TIMESPAN_YEAR);
            SendMessage(hrb, BM_SETCHECK, BST_CHECKED, 0);
            EnableWindow(hmonthcb, FALSE);
            EnableWindow(hyearedit, TRUE);

        } else {
            HWND hrb = GetDlgItem(hwnd, IDC_TIMESPAN_RANGE);
            SendMessage(hrb, BM_SETCHECK, BST_CHECKED, 0);
            EnableWindow(hmonthcb, FALSE);
            EnableWindow(hyearedit, FALSE);
        }

        return TRUE;

    } else if (msg == WM_COMMAND) {
        if (LOWORD(wp) == IDC_TIMESPAN_MONTH && IsDlgButtonChecked(hwnd, IDC_TIMESPAN_MONTH) == BST_CHECKED) {
            HWND hmonthcb = GetDlgItem(hwnd, IDC_MONTHCB);
            EnableWindow(hmonthcb, TRUE);
            HWND hedit = GetDlgItem(hwnd, IDC_YEAREDIT);
            EnableWindow(hedit, TRUE);

        } else if (LOWORD(wp) == IDC_TIMESPAN_YEAR && IsDlgButtonChecked(hwnd, IDC_TIMESPAN_YEAR) == BST_CHECKED) {
            HWND hmonthcb = GetDlgItem(hwnd, IDC_MONTHCB);
            EnableWindow(hmonthcb, FALSE);
            HWND hedit = GetDlgItem(hwnd, IDC_YEAREDIT);
            EnableWindow(hedit, TRUE);

        } else if (LOWORD(wp) == IDC_TIMESPAN_RANGE && IsDlgButtonChecked(hwnd, IDC_TIMESPAN_RANGE) == BST_CHECKED) {
            HWND hmonthcb = GetDlgItem(hwnd, IDC_MONTHCB);
            EnableWindow(hmonthcb, FALSE);
            HWND hedit = GetDlgItem(hwnd, IDC_YEAREDIT);
            EnableWindow(hedit, FALSE);

        } else if (LOWORD(wp) == IDOK) {
            if (IsDlgButtonChecked(hwnd, IDC_TIMESPAN_MONTH) == BST_CHECKED)
                ts->rangetype = RANGE_MONTH;
            else if (IsDlgButtonChecked(hwnd, IDC_TIMESPAN_YEAR) == BST_CHECKED)
                ts->rangetype = RANGE_YEAR;
            else if (IsDlgButtonChecked(hwnd, IDC_TIMESPAN_RANGE) == BST_CHECKED)
                ts->rangetype = RANGE_CUSTOM;

            HWND hyearedit = GetDlgItem(hwnd, IDC_YEAREDIT);
            int yearlen = GetWindowTextLength(hyearedit) + 1;
            wchar_t *wyear = ArenaAlloc(&scratch, yearlen * sizeof(wchar_t));
            GetWindowText(hyearedit, wyear, yearlen);
            int year = _wtoi(wyear);
            if (year == 0) {
                MessageBox(hwnd, WStringFromUTF8(&scratch, "Please enter a valid year"), L"Error", MB_ICONERROR);
                return TRUE;
            }

            HWND hmonthcb = GetDlgItem(hwnd, IDC_MONTHCB);
            int monthsel = SendMessage(hmonthcb, CB_GETCURSEL, 0, 0);
            if (monthsel < 0 || monthsel >= 12)
                monthsel = ts->date1.month-1;

            ts->date1.year = year;
            ts->date1.month = monthsel+1;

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

