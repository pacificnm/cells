#include <sqlite3.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>

#include "arrange.h"
#include "eval.h"
#include "format.h"
#include "profile.h"
#include "tinyxlsx.h"
#include "workbook.h"
#include "xlsx.h"

using namespace cells;
static int failed = 0, passed = 0;
static void check(const std::string& got, const std::string& want, const std::string& what, int line) {
    if (got == want) { ++passed; return; }
    ++failed;
    std::cout << std::unitbuf << "line " << line << ": " << what << "\n  got  [" << got << "]\n  want [" << want << "]\n";
}
#define EQ(got, want) check(got, want, #got, __LINE__)
#define OK(x) check((x) ? "true" : "false", "true", #x, __LINE__)

struct T {
    Workbook wb;
    int a, b;
    T() { a = wb.addSheet("Budget"); b = wb.addSheet("Q1 Sales"); }
    void set(const char* cell, const std::string& t, int s = 0) {
        const auto r = findRefs(cell)[0].range;
        if (auto e = wb.setInput(s ? s : a, r.r0, r.c0, t)) { ++failed; std::cout << "couldn't set " << cell << " to " << t << ": " << *e << "\n"; }
    }
    std::string get(const char* cell, int s = 0) { const auto r = findRefs(cell)[0].range; return wb.display(s ? s : a, r.r0, r.c0); }
    std::string raw(const char* cell, int s = 0) { const auto r = findRefs(cell)[0].range; return valueToText(wb.valueAt(s ? s : a, r.r0, r.c0)); }
    std::string in(const char* cell, int s = 0) { const auto r = findRefs(cell)[0].range; return wb.inputText(s ? s : a, r.r0, r.c0); }
    std::string f(const std::string& formula) { set("Z100", formula); return raw("Z100"); }
    std::string bad(const std::string& formula) { auto e = wb.setInput(a, 200, 0, formula); return e ? *e : "(accepted)"; }
};

static void operators() {
    T t;
#define F(x, y) check(t.f(x), y, x, __LINE__)
    F("=1+2*3", "7"); F("=(1+2)*3", "9"); F("=-2^2", "4"); F("=2^3^2", "64"); F("=2^-1", "0.5"); F("=50%", "0.5"); F("=10-5-2", "3");
    F("=\"5\"+3", "8"); F("=\"a\"&1&TRUE", "a1TRUE"); F("=\"a\"+1", "#VALUE!"); F("=1/0", "#DIV/0!"); F("=0.1+0.2=0.3", "TRUE"); F("=0.1+0.2", "0.3");
    F("=\"ABC\"=\"abc\"", "TRUE"); F("=\"a\">1", "TRUE"); F("=TRUE>\"z\"", "TRUE"); F("=1<>2", "TRUE"); F("=2>=2", "TRUE"); F("=TRUE+1", "2");
    F("=\"say \"\"hi\"\"\"", "say \"hi\""); F("=1e3", "1000"); F("=10^400", "#NUM!"); F("=0^0", "#NUM!"); F("=NOPE(1)", "#NAME?"); F("=\"$1,200.50\"+0", "1200.5");
    F("=\"12%\"*100", "12"); F("=\"2027-01-14\"+0", "46401"); F("=--\"3\"", "3"); F("=#N/A", "#N/A"); F("=1&\"\"", "1"); F("=1/3", "0.333333333333333");
    EQ(t.bad("=SUM(B6:D6"), "Missing a closing bracket"); EQ(t.bad("=1+"), "The formula ends too soon"); EQ(t.bad("=Nope!A1"), "There's no sheet called Nope");
    EQ(t.bad("=1)"), "There's an extra closing bracket"); EQ(t.bad("=\"abc"), "Missing a closing quotation mark"); EQ(t.bad("=foo"), "Cells doesn't recognize \"foo\"");
    EQ(t.bad("=" + std::string(5000, '(') + "1"), "This formula has too many levels of brackets"); EQ(t.bad("=" + std::string(5000, '-') + "1"), "This formula is too long");
    // Thousands of operators in a row stay shallow enough to run, or give an error, but never crash.
    std::string longSum = "=1"; for (int i = 0; i < 1400; ++i) longSum += "+1";
    F(longSum, "1401");
    longSum = "=1"; for (int i = 0; i < 16000; ++i) longSum += "+1";
    F(longSum, "#NUM!");
}

static void functions() {
    T t;
    const char* names[] = {"north", "south", "North", "east", ""};
    for (int i = 0; i < 4; ++i) { t.set(("A" + std::to_string(i + 1)).c_str(), names[i]); t.set(("B" + std::to_string(i + 1)).c_str(), std::to_string((i + 1) * 10)); }
    t.set("B5", "text"); t.set("C1", "TRUE"); t.set("D1", "1"); t.set("D2", "3"); t.set("D3", "5"); t.set("D4", "7");
    F("=SUM(B1:B5)", "100"); F("=SUM(B:B)", "100"); F("=SUM(1,\"2\",TRUE)", "4"); F("=SUM(C1)", "0"); F("=SUM(\"x\")", "#VALUE!"); F("=AVERAGE(B1:B5)", "25"); F("=AVERAGE(A1:A3)", "#DIV/0!");
    F("=MIN(B1:B4,5)", "5"); F("=MAX(B1:B4)", "40"); F("=MAX(A1:A2)", "0"); F("=COUNT(B1:B5)", "4"); F("=COUNTA(B1:B6)", "5"); F("=COUNTBLANK(B1:B10)", "5");
    F("=ROUND(2.675,2)", "2.68"); F("=ROUND(-2.5,0)", "-3"); F("=ROUND(1234,-2)", "1200"); F("=ROUNDUP(2.01,0)", "3"); F("=ROUNDDOWN(-2.9,0)", "-2"); F("=INT(-1.5)", "-2"); F("=ABS(-3)", "3");
    F("=MOD(-3,2)", "1"); F("=MOD(3,-2)", "-1"); F("=MOD(3,0)", "#DIV/0!"); F("=POWER(2,10)", "1024"); F("=SQRT(16)", "4"); F("=SQRT(-1)", "#NUM!"); F("=PRODUCT(2,3,4)", "24");
    F("=SUMPRODUCT(B1:B4,D1:D4)", "500"); F("=SUMPRODUCT((A1:A4=\"north\")*B1:B4)", "40"); F("=MEDIAN(1,3,2,4)", "2.5"); F("=LARGE(B1:B4,2)", "30"); F("=SMALL(B1:B4,1)", "10"); F("=LARGE(B1:B4,9)", "#NUM!");
    F("=SUMIF(A1:A4,\"north\",B1:B4)", "40"); F("=SUMIF(B1:B4,\">15\")", "90"); F("=SUMIFS(B1:B4,A1:A4,\"*th\",B1:B4,\">10\")", "50"); F("=COUNTIF(A1:A4,\"?orth\")", "2"); F("=COUNTIF(A1:A10,\"\")", "6");
    F("=COUNTIF(A1:A10,\"<>north\")", "8"); F("=COUNTIFS(A1:A4,\"north\",B1:B4,\"<=10\")", "1"); F("=AVERAGEIF(A1:A4,\"north\",B1:B4)", "20"); F("=AVERAGEIFS(B1:B4,A1:A4,\"zz\")", "#DIV/0!"); F("=COUNTIF(B1:B4,20)", "1");
    F("=IF(1>2,\"y\",\"n\")", "n"); F("=IF(FALSE,1)", "FALSE"); F("=IF(TRUE,1,1/0)", "1"); F("=IFS(FALSE,1,TRUE,2)", "2"); F("=IFS(FALSE,1)", "#N/A"); F("=AND(TRUE,1)", "TRUE"); F("=OR(FALSE,0)", "FALSE"); F("=NOT(0)", "TRUE");
    F("=IFERROR(1/0,\"oops\")", "oops"); F("=IFERROR(5,0)", "5"); F("=IFNA(MATCH(\"q\",A1:A4,0),\"none\")", "none"); F("=IFNA(1/0,2)", "#DIV/0!"); F("=SWITCH(2,1,\"a\",2,\"b\",\"c\")", "b"); F("=SWITCH(9,1,\"a\",\"c\")", "c");
    F("=VLOOKUP(\"south\",A1:B4,2,FALSE)", "20"); F("=VLOOKUP(6,D1:D4,1)", "5"); F("=VLOOKUP(\"zz\",A1:B4,2,FALSE)", "#N/A"); F("=VLOOKUP(\"south\",A1:B4,3,FALSE)", "#REF!"); F("=HLOOKUP(\"north\",A1:B2,2,FALSE)", "south");
    F("=XLOOKUP(\"east\",A1:A4,B1:B4)", "40"); F("=XLOOKUP(\"zz\",A1:A4,B1:B4,\"none\")", "none"); F("=XLOOKUP(6,D1:D4,B1:B4,,-1)", "30"); F("=XLOOKUP(6,D1:D4,B1:B4,,1)", "40"); F("=XLOOKUP(\"north\",A1:A4,B1:B4,,0,-1)", "30");
    F("=INDEX(A1:B4,2,2)", "20"); F("=INDEX(B1:B4,3)", "30"); F("=SUM(INDEX(A1:B4,0,2))", "100"); F("=INDEX(A1:B4,9,1)", "#REF!"); F("=MATCH(5,D1:D4,0)", "3"); F("=MATCH(6,D1:D4)", "3"); F("=CHOOSE(2,\"a\",\"b\")", "b");
    F("=LEFT(\"héllo\",2)", "hé"); F("=RIGHT(\"hello\",3)", "llo"); F("=MID(\"hello\",2,3)", "ell"); F("=LEN(\"héllo\")", "5"); F("=TRIM(\"  a   b \")", "a b"); F("=UPPER(\"é a\")", "É A"); F("=LOWER(\"ABC\")", "abc");
    F("=CONCAT(A1:A2,\"!\")", "northsouth!"); F("=TEXTJOIN(\", \",TRUE,A1:A6)", "north, south, North, east"); F("=SUBSTITUTE(\"a-b-c\",\"-\",\"+\",2)", "a-b+c"); F("=FIND(\"l\",\"hello\")", "3"); F("=FIND(\"L\",\"hello\")", "#VALUE!"); F("=SEARCH(\"L?o\",\"hello\")", "3");
    F("=TEXT(1234.5,\"$#,##0.00\")", "$1,234.50"); F("=TEXT(0.1235,\"0.0%\")", "12.4%"); F("=TEXT(46401,\"dddd, mmm d, yyyy\")", "Thursday, Jan 14, 2027"); F("=VALUE(\"1,000\")", "1000");
    F("=DATE(2027,1,14)", "46401"); F("=DATE(2027,14,1)", "46784"); F("=DATE(1900,1,1)", "1"); F("=DATE(1900,3,1)", "61"); F("=DATE(1970,1,1)", "25569"); F("=YEAR(46401)", "2027"); F("=MONTH(46401)", "1"); F("=DAY(46401)", "14"); F("=DAY(60)", "29");
    F("=WEEKDAY(46401)", "5"); F("=WEEKDAY(46401,2)", "4"); F("=WEEKDAY(46401,3)", "3"); F("=EDATE(DATE(2027,1,31),1)=DATE(2027,2,28)", "TRUE"); F("=EOMONTH(DATE(2028,2,3),0)=DATE(2028,2,29)", "TRUE");
    F("=DATEDIF(DATE(2020,1,15),DATE(2027,1,14),\"Y\")", "6"); F("=DATEDIF(DATE(2020,1,15),DATE(2027,1,14),\"YM\")", "11"); F("=DATEDIF(DATE(2027,1,31),DATE(2027,3,1),\"MD\")", "1"); F("=TODAY()=INT(NOW())", "TRUE");
    F("=ISBLANK(Q1)", "TRUE"); F("=ISNUMBER(B1)", "TRUE"); F("=ISNUMBER(\"1\")", "FALSE"); F("=ISERROR(1/0)", "TRUE"); F("=Q1", "0");
    OK(builtinFunctions().size() > 400);
    { std::string last; for (auto& f : builtinFunctions()) { OK(!f.name[0] || std::string(f.help).size() > 3); if (!findBuiltin(f.name) || findBuiltin(f.name)->help != f.help) { OK(!"listed twice"); std::cout << f.name << "\n"; } } }
}

static void formats() {
    auto fm = [](double v, const char* f) { return formatValue(Value::number(v), f); };
    EQ(fm(1234.5, "#,##0.00"), "1,234.50"); EQ(fm(-1234.5, "$#,##0.00"), "-$1,234.50"); EQ(fm(0.5, "0%"), "50%"); EQ(fm(-5, "0;(0)"), "(5)"); EQ(fm(0, "0;-0;\"zero\""), "zero"); EQ(fm(1234567, "0.0,,\"M\""), "1.2M");
    EQ(fm(0.05, ".00"), ".05"); EQ(fm(5, "000"), "005"); EQ(fm(12345, "0.00E+00"), "1.23E+04"); EQ(fm(1.005, "0.00"), "1.01"); EQ(fm(-0.001, "0.00"), "0.00"); EQ(fm(1e15, "#,##0"), "1,000,000,000,000,000");
    EQ(fm(46401.604166666664, "m/d/yyyy h:mm AM/PM"), "1/14/2027 2:30 PM"); EQ(fm(1.5, "[h]:mm"), "36:00"); EQ(fm(46023, "[s]"), "3976387200"); EQ(fm(2958465, "[m]"), "4260189600"); EQ(fm(0.999999999, "h:mm:ss"), "0:00:00"); EQ(fm(46401, "yy-mm-dd ddd"), "27-01-14 Thu");
    EQ(fm(123456789012.0, ""), "1.23457E+11"); EQ(fm(0.1 + 0.2, ""), "0.3"); EQ(fm(1.0 / 3, ""), "0.333333333"); EQ(fm(1e-10, ""), "1E-10"); EQ(fm(-1.0 / 3, ""), "-0.333333333"); EQ(fm(100000, ""), "100000");
    EQ(changeDecimals("$#,##0", 1), "$#,##0.0"); EQ(changeDecimals("0.0%", -1), "0%"); EQ(changeDecimals("", 1), "0.0");
    // Formats that Excel workbooks use
    EQ(fm(123456789, "000-00-0000"), "123-45-6789"); EQ(fm(1234, "000-00-0000"), "000-00-1234"); EQ(fm(5551234567, "[<=9999999]###-####;(###) ###-####"), "(555) 123-4567"); EQ(fm(5551234, "[<=9999999]###-####;(###) ###-####"), "555-1234");
    EQ(fm(-7, "[<0]\"low \"0;[>10]\"high \"0;0"), "low 7"); EQ(fm(20, "[<0]\"low \"0;[>10]\"high \"0;0"), "high 20"); EQ(fm(5, "[<0]\"low \"0;[>10]\"high \"0;0"), "5");
    EQ(fm(2.75, "# ?/?"), "2 3/4"); EQ(fm(-0.5, "# ?/?"), "-1/2"); EQ(fm(3, "# ?/?"), "3"); EQ(fm(0.99, "# ?/?"), "1"); EQ(fm(0.36, "# ?\?/?\?"), "9/25"); EQ(fm(1.3, "# ?/8"), "1 2/8"); EQ(fm(1.5, "?/?"), "3/2");
    EQ(fm(0, "_($* #,##0.00_);_($* (#,##0.00);_($* \"-\"?\?_);_(@_)"), " $-   "); EQ(fm(-1234.5, "_($* #,##0.00_);_($* (#,##0.00);_($* \"-\"?\?_);_(@_)"), " $(1,234.50)"); EQ(fm(1234.5, "#,##0.00 [$€-407]"), "1,234.50 €"); EQ(fm(5, "0_€"), "5 ");
    EQ(fm(1.5, "0.0?"), "1.5 ");
    auto in = [](const char* s) { const Input i = parseInput(s); return valueToText(i.value) + "|" + i.format; };
    EQ(in("$1,234.50"), "1234.5|$#,##0.00"); EQ(in("12%"), "0.12|0%"); EQ(in("1/14/2027"), "46401|m/d/yyyy"); EQ(in("Jan 14, 2027"), "46401|mmm d, yyyy"); EQ(in("2:30 PM").substr(0, 9), "0.6041666"); EQ(in("'007"), "007|"); EQ(in("007"), "7|");
    EQ(in("1,23"), "1,23|"); EQ(in("2/30/2027"), "2/30/2027|"); EQ(in("(50)"), "-50|"); EQ(in("1-2"), "1-2|"); EQ(in("-"), "-|"); EQ(in("e5"), "e5|"); EQ(in("nan"), "nan|"); EQ(in("0x10"), "0x10|");
    EQ(editText(Value::text("123"), ""), "'123"); EQ(editText(Value::number(0.12), "0%"), "12%");
    EQ(styleToJson(styleFromJson("{\"bold\":true,\"format\":\"\\\"a\\\" 0\",\"color\":255}")), "{\"bold\":true,\"color\":255,\"format\":\"\\\"a\\\" 0\"}");
}

// Values fill the cells beside and below a formula.
static void blocks() {
    T t;
    const char* rows[][3] = {{"Bob", "3", "10"}, {"ann", "1", "20"}, {"Cy", "2", "30"}, {"Ann", "5", "40"}};
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 3; ++j) t.set((std::string(1, char('A' + j)) + std::to_string(i + 1)).c_str(), rows[i][j]);
    auto all = [&](const std::string& f) { t.set("Z100", "=ARRAYTOTEXT(" + f + ",1)"); return t.raw("Z100"); };
#define A(x, y) check(all(x), y, x, __LINE__)
    A("SORT(A1:B4,2)", "{\"ann\",1;\"Cy\",2;\"Bob\",3;\"Ann\",5}"); A("SORT(A1:A4,1,-1)", "{\"Cy\";\"Bob\";\"ann\";\"Ann\"}"); A("SORT(A1:C4,{1,2},{1,-1})", "{\"Ann\",5,40;\"ann\",1,20;\"Bob\",3,10;\"Cy\",2,30}"); A("SORT({3,1,2},1,1,TRUE)", "{1,2,3}");
    A("SORTBY(A1:A4,C1:C4,-1)", "{\"Ann\";\"Cy\";\"ann\";\"Bob\"}"); A("SORT(B1:B6)", "{1;2;3;5;;}"); F("=SORT(A1:A4,3)", "#VALUE!");
    A("FILTER(A1:B4,C1:C4>15)", "{\"ann\",1;\"Cy\",2;\"Ann\",5}"); A("FILTER(A1:A4,C1:C4>99,\"none\")", "{\"none\"}"); F("=FILTER(A1:A4,C1:C4>99)", "#CALC!"); F("=FILTER(A1:A4,C1:C3>1)", "#VALUE!"); A("FILTER(A1:C2,{1,0,1})", "{\"Bob\",10;\"ann\",20}"); A("FILTER(B:B,(B:B>1)*(B:B<5))", "{3;2}"); A("FILTER(A1:A4,(B1:B4>1)*(C1:C4>10))", "{\"Cy\";\"Ann\"}");
    A("UNIQUE(A1:A4)", "{\"Bob\";\"ann\";\"Cy\"}"); A("UNIQUE(A1:A4,FALSE,TRUE)", "{\"Bob\";\"Cy\"}"); A("UNIQUE({1,1,2},TRUE)", "{1,2}"); A("UNIQUE({1,2;1,2;1,3})", "{1,2;1,3}");
    A("SEQUENCE(2,3)", "{1,2,3;4,5,6}"); A("SEQUENCE(3,1,10,-5)", "{10;5;0}"); A("TRANSPOSE(A1:B2)", "{\"Bob\",\"ann\";3,1}"); A("TAKE(B1:C4,-1)", "{5,40}"); A("TAKE(B1:C4,2,-1)", "{10;20}"); A("DROP(B1:C4,1,1)", "{20;30;40}"); A("DROP(B1:C4,-3)", "{3,10}"); F("=DROP(B1:C4,9)", "#CALC!");
    A("CHOOSECOLS(A1:C2,3,1)", "{10,\"Bob\";20,\"ann\"}"); A("CHOOSEROWS(B1:C4,-1,1)", "{5,40;3,10}"); F("=CHOOSEROWS(A1:A4,5)", "#VALUE!"); A("VSTACK(B1:B2,{7,8})", "{3,#N/A;1,#N/A;7,8}"); A("HSTACK(B1:B2,C1:C2)", "{3,10;1,20}");
    A("TOCOL(B1:C2)", "{3;10;1;20}"); A("TOROW(B1:C2,0,TRUE)", "{3,1,10,20}"); A("TOCOL(B3:B6,1)", "{2;5}"); A("WRAPROWS({1,2,3,4,5},2,0)", "{1,2;3,4;5,0}"); A("WRAPCOLS({1,2,3},2)", "{1,3;2,#N/A}"); A("EXPAND({1,2},2,3,0)", "{1,2,0;0,0,0}");
    A("TEXTSPLIT(\"a,b;c\",\",\",\";\")", "{\"a\",\"b\";\"c\",#N/A}"); A("TEXTSPLIT(\"a--b-c\",\"-\",,TRUE)", "{\"a\",\"b\",\"c\"}"); F("=TEXTBEFORE(\"a-b-c\",\"-\",2)", "a-b"); F("=TEXTAFTER(\"a-b-c\",\"-\",-1)", "c"); F("=TEXTBEFORE(\"abc\",\"-\")", "#N/A"); F("=TEXTAFTER(\"aXb\",\"x\",1,1)", "b"); F("=TEXTBEFORE(\"abc\",\"-\",,,1)", "abc"); F("=TEXTAFTER(\"abc\",\"-\",,,,\"no\")", "no");
    A("XMATCH({\"cy\",\"zed\"},A1:A4)", "{3,#N/A}"); F("=XMATCH(25,C1:C4,-1)", "2"); F("=XMATCH(25,C1:C4,1)", "3"); F("=XMATCH(\"a*\",A1:A4,2,-1)", "4"); A("VLOOKUP({\"Bob\";\"Cy\"},A1:C4,3,FALSE)", "{10;30}"); A("MODE.MULT({1,2,2,3,3})", "{2;3}"); F("=PERCENTOF(B1:B2,B1:B4)*11", "4");
    A("UPPER(A1:A2)&\"!\"", "{\"BOB!\";\"ANN!\"}"); A("IF(B1:B4>2,\"hi\",\"lo\")", "{\"hi\";\"lo\";\"lo\";\"hi\"}"); A("IFERROR({1,0}/{1,0},9)", "{1,9}"); F("=SUM(LEN(A1:A4))", "11"); A("COUNTIF(A1:A4,{\"ann\",\"cy\"})", "{2,1}"); F("=ERF(1)=ERF(0,1)", "TRUE"); F("=CONCATENATE(A1:A2)", "Bob");
    F("=AGGREGATE(9,6,{1,2})", "#VALUE!"); F("=AGGREGATE(14,6,B1:B4/(B1:B4>1),1)", "5"); F("=AGGREGATE(9,6,B1:B4)", "11");
    // LET and LAMBDA
    F("=LET(x,5,y,x+1,x*y)", "30"); F("=LET(x,1,LET(x,x+1,x)+x)", "3"); F("=LET(x,1/0,IFERROR(x,7))", "7"); F("=LET(r,B1:B4,SUM(r)/COUNT(r))", "2.75"); F("=REDUCE(0,B1:B4,LAMBDA(a,b,a+b^2))", "39"); A("SCAN(0,B1:B4,LAMBDA(a,b,a+b))", "{3;4;6;11}"); A("MAP(B1:B2,C1:C2,LAMBDA(x,y,x*y))", "{30;20}"); A("BYROW(B1:C2,LAMBDA(r,SUM(r)))", "{13;21}"); A("BYCOL(B1:C4,LAMBDA(c,MAX(c)))", "{5,40}"); A("MAKEARRAY(2,2,LAMBDA(r,c,r*10+c))", "{11,12;21,22}");
    F("=LET(f,LAMBDA(x,x*2),f(4)+f(1))", "10"); F("=LAMBDA(x,x)", "#CALC!"); F("=MAP(B1:B4,3)", "#VALUE!"); EQ(t.bad("=x+1"), "Cells doesn't recognize \"x\""); EQ(t.bad("=LET(x,1)"), "LET ends with a calculation that uses its names"); EQ(t.bad("={1,2;3}"), "Every row in { } needs the same number of values"); EQ(t.bad("={A1}"), "Lists in { } can hold only plain values");
    t.set("Z100", "=let(Total, 5, total*2)"); EQ(t.in("Z100"), "=LET(Total, 5, total*2)"); t.set("Z100", "=SUM({1,-2;\"a\",TRUE})"); EQ(t.in("Z100"), "=SUM({1,-2;\"a\",TRUE})"); EQ(t.raw("Z100"), "-1");
    t.set("Z100", "");
    // Filling cells
    Workbook& w = t.wb;
    t.set("E1", "=SORT(A1:B4)"); EQ(t.get("E1"), "ann"); EQ(t.get("F2"), "5"); EQ(t.get("E4"), "Cy"); EQ(t.in("F2"), "5"); OK(w.filledBy(t.a, 1, 5) == key(t.a, 0, 4)); OK(!w.filledBy(t.a, 0, 4));
    t.set("H1", "=SUM(F1:F4)"); t.set("H2", "=F3*2"); t.set("H3", "=ROWS(E1#)"); t.set("H4", "=SUM(E1#)"); EQ(t.in("H3"), "=ROWS(E1#)"); EQ(t.raw("H1"), "11"); EQ(t.raw("H2"), "6"); EQ(t.raw("H3"), "4"); EQ(t.raw("H4"), "11");
    t.set("B1", "30"); EQ(t.raw("H1"), "38"); EQ(t.raw("H2"), "60"); EQ(t.raw("H4"), "38"); w.undo(); EQ(t.raw("H2"), "6"); EQ(t.raw("F3"), "3"); w.redo(); EQ(t.raw("F3"), "30"); w.undo();
    t.set("E1", "=FILTER(A1:B4,B1:B4>1)"); EQ(t.get("E4"), ""); EQ(t.get("F3"), "5"); EQ(t.raw("H3"), "3"); EQ(t.raw("H1"), "10"); t.set("B2", "9"); EQ(t.get("E4"), "Ann"); EQ(t.raw("H3"), "4"); w.undo(); EQ(t.get("E4"), ""); EQ(t.raw("H3"), "3");
    // Something in the way
    t.set("E3", "mine"); EQ(t.get("E1"), "#SPILL!"); EQ(t.get("E2"), ""); EQ(t.get("E3"), "mine"); EQ(t.raw("H1"), "0"); t.set("E3", ""); EQ(t.get("E1"), "Bob"); EQ(t.get("E3"), "Ann"); w.undo(); EQ(t.get("E1"), "#SPILL!"); w.redo(); EQ(t.get("E3"), "Ann"); EQ(t.raw("H1"), "10");
    w.clear(t.a, {1, 4, 1, 5}); EQ(t.get("E2"), "Cy");  // clearing a filled cell leaves it to the formula
    t.set("E1", "x"); EQ(t.get("E2"), ""); EQ(t.get("F1"), ""); EQ(t.raw("H3"), "#REF!"); w.undo(); EQ(t.get("F2"), "2"); EQ(t.raw("H3"), "3");
    t.set("E6", "=SEQUENCE(2)"); t.set("E5", "=SEQUENCE(3)"); EQ(t.get("E5"), "#SPILL!"); t.set("E6", ""); EQ(t.get("E7"), "3"); t.set("E5", ""); EQ(t.get("E7"), "");
    // Rows, columns, copies, sorting and sheets
    w.insertLines(t.a, true, 1, 1); EQ(t.get("E2"), "Cy"); EQ(t.get("E3"), "Ann"); EQ(t.get("E4"), ""); EQ(t.in("E1"), "=FILTER(A1:B5, B1:B5>1)"); w.undo(); EQ(t.get("E2"), "Cy"); EQ(t.in("E1"), "=FILTER(A1:B4, B1:B4>1)");
    w.deleteLines(t.a, true, 2, 1); EQ(t.get("E2"), "Ann"); EQ(t.get("E3"), ""); w.undo(); EQ(t.get("E3"), "Ann"); w.insertLines(t.a, false, 0, 1); EQ(t.get("G3"), "5"); EQ(t.get("F3"), "Ann"); EQ(t.get("E3"), ""); w.undo(); EQ(t.get("F3"), "5");
    w.copyCells(t.a, {0, 4, 2, 5}, t.a, 19, 4); EQ(t.in("E20"), "=FILTER(A20:B23, B20:B23>1)"); w.undo(); w.copyCells(t.a, {1, 4, 2, 5}, t.a, 19, 4); EQ(t.in("E20"), "Cy"); EQ(t.get("F21"), "5"); OK(!w.filledBy(t.a, 19, 4)); w.undo();
    w.moveCells(t.a, {0, 4, 0, 4}, t.a, 30, 4); EQ(t.get("E31"), "Bob"); EQ(t.get("F33"), "5"); EQ(t.get("E2"), ""); EQ(t.in("H3"), "=ROWS(E31#)"); EQ(t.raw("H3"), "3"); w.undo(); EQ(t.get("E33"), ""); EQ(t.get("E2"), "Cy");
    const int d = w.duplicateSheet(t.a); EQ(t.get("F3", d), "5"); t.set("B4", "6", d); EQ(t.get("F3", d), "6"); EQ(t.get("F3"), "5");
    t.set("J1", "=F3+1"); t.set("F9", "=SEQUENCE(J1)"); EQ(t.get("F14"), "6"); t.set("B4", "2"); EQ(t.get("F11"), "3"); EQ(t.get("F12"), ""); t.set("F9", "");
    t.set("L1", "=SEQUENCE(L2)"); OK(t.raw("L1") != ""); t.set("L1", ""); t.set("M1", "=SEQUENCE(COUNT(M1:M9)+2)"); OK(t.raw("M1")[0] == '#'); t.set("M1", "");
    // Cells read as they are picked
    F("=OFFSET(A1,2000000000,0,2000000000)", "#REF!");
    t.set("N1", "4"); t.set("N2", "=OFFSET(N1,0,0)*2"); t.set("N3", "=INDIRECT(\"N\"&2)+1"); EQ(t.raw("N3"), "9"); t.set("N1", "5"); EQ(t.raw("N2"), "10"); EQ(t.raw("N3"), "11"); t.set("N4", "=SUM(OFFSET(N1,0,0,3))"); EQ(t.raw("N4"), "26"); t.set("N1", "1"); EQ(t.raw("N4"), "6");
    t.set("P1", "1"); t.set("P2", "2"); t.set("P3", "=SUBTOTAL(9,P1:P2)"); t.set("P4", "=SUBTOTAL(109,P1:P3)"); EQ(t.raw("P4"), "3"); w.setSize(t.a, true, 0, 0, 0); EQ(t.raw("P4"), "2"); EQ(t.raw("P3"), "3"); w.undo(); EQ(t.raw("P4"), "3");
    t.set("Q1", "=ROW()&\",\"&COLUMN()"); EQ(t.raw("Q1"), "1,17"); t.set("Q2", "=@B1:B4"); EQ(t.raw("Q2"), "1"); EQ(t.in("Q2"), "=@B1:B4"); t.set("Q3", "=FORMULATEXT(Q2)"); EQ(t.raw("Q3"), "=@B1:B4"); t.set("Q4", "=CELL(\"address\",B2)"); EQ(t.raw("Q4"), "$B$2");
    // Saved and opened again
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cells-tests";
    fs::create_directories(dir);
    const std::string p = (dir / "blocks.cells").string();
    const std::string first = (dir / "blocks0.cells").string();
    fs::remove(p); fs::remove(first);
    std::string err;
    OK(w.create(first, &err)); OK(w.saveCopy(p, &err)); EQ(err, "");
    { Workbook v; OK(v.open(p, &err)); EQ(v.display(t.a, 1, 4), "Cy"); OK(v.filledBy(t.a, 1, 4) == key(t.a, 0, 4)); EQ(v.inputText(t.a, 1, 4), "Cy"); v.setInput(t.a, 0, 0, "Zoe"); EQ(v.display(t.a, 0, 4), "Zoe"); v.setInput(t.a, 0, 4, ""); EQ(v.display(t.a, 1, 4), ""); EQ(v.display(t.a, 0, 5), ""); OK(v.flush(&err)); }
    { Workbook v; OK(v.open(p, &err)); EQ(v.display(t.a, 1, 4), ""); OK(!v.filledBy(t.a, 1, 4)); }
    fs::remove(p);
    // Random numbers stay until something changes them
    t.set("R1", "=RANDARRAY(2,2,1,6,TRUE)"); OK(w.valueAt(t.a, 1, 18).isNumber()); t.set("R4", "=RANDBETWEEN(3,3)"); EQ(t.raw("R4"), "3");
}

static void workbook() {
    T t;
    // Links between sheets
    t.set("B2", "100", t.b); t.set("B3", "$250.00", t.b);
    t.set("A1", "=SUM('Q1 Sales'!B2:B3)"); t.set("A2", "=A1*2");
    EQ(t.raw("A2"), "700");
    t.set("B2", "150", t.b);
    EQ(t.raw("A2"), "800");
    std::string why;
    OK(t.wb.renameSheet(t.b, "Sales", &why)); EQ(t.in("A1"), "=SUM(Sales!B2:B3)");
    OK(!t.wb.renameSheet(t.b, "budget", &why)); EQ(why, "There's already a sheet called budget.");
    t.wb.removeSheet(t.b); EQ(t.raw("A2"), "#REF!"); EQ(t.in("A1"), "=SUM(#REF!)");
    t.wb.undo(); EQ(t.raw("A2"), "800"); EQ(t.in("A1"), "=SUM(Sales!B2:B3)");
    t.wb.redo(); EQ(t.raw("A2"), "#REF!"); t.wb.undo();
    const int other = t.wb.addSheet("Sales2"); (void)other;
    // Undo and redo
    t.set("C1", "1"); t.set("C1", "2"); t.wb.undo(); EQ(t.raw("C1"), "1"); t.wb.undo(); EQ(t.raw("C1"), ""); t.wb.redo(); t.wb.redo(); EQ(t.raw("C1"), "2");
    // Loops
    t.set("D1", "=D2+1"); t.set("D2", "=D1+1"); t.set("D3", "=D2"); EQ(t.raw("D1"), "#CIRC!"); EQ(t.raw("D3"), "#CIRC!"); t.set("D2", "5"); EQ(t.raw("D1"), "6"); EQ(t.raw("D3"), "5");
    t.set("D4", "=D4"); EQ(t.raw("D4"), "#CIRC!"); t.set("D4", "=SUM(D:D)"); EQ(t.raw("D4"), "#CIRC!"); t.set("D4", "");
    // Rows and columns
    T u;
    for (int i = 1; i <= 5; ++i) u.set(("A" + std::to_string(i)).c_str(), std::to_string(i));
    u.set("B1", "=SUM(A1:A5)"); u.set("B2", "=A5"); u.set("B3", "=$A$3+A:A*0"); u.set("A1", "=Budget!A4", u.b);
    u.wb.insertLines(u.a, true, 2, 2); EQ(u.in("B1"), "=SUM(A1:A7)"); EQ(u.in("B2"), "=A7"); EQ(u.in("A1", u.b), "=Budget!A6"); EQ(u.raw("B1"), "15"); EQ(u.raw("A1", u.b), "4");
    u.wb.deleteLines(u.a, true, 5, 1); EQ(u.in("A1", u.b), "=#REF!"); EQ(u.raw("B1"), "11"); u.wb.undo(); EQ(u.raw("B1"), "15"); EQ(u.raw("A1", u.b), "4"); u.wb.undo(); EQ(u.in("B1"), "=SUM(A1:A5)");
    u.wb.insertLines(u.a, false, 0, 1); EQ(u.in("C1"), "=SUM(B1:B5)"); u.wb.undo();
    // Copy, cut and fill
    u.wb.copyCells(u.a, {0, 1, 1, 1}, u.a, 0, 3); EQ(u.in("D2"), "=C5"); EQ(u.in("D1"), "=SUM(C1:C5)");
    u.wb.moveCells(u.a, {0, 0, 4, 0}, u.a, 0, 6); EQ(u.in("B1"), "=SUM(G1:G5)"); EQ(u.raw("B1"), "15"); u.wb.undo();
    u.wb.moveCells(u.a, {0, 1, 0, 1}, u.b, 4, 4); EQ(u.in("E5", u.b), "=SUM(Budget!A1:A5)"); u.wb.undo();
    u.wb.fill(u.a, {0, 0, 1, 0}, {0, 0, 6, 0}); EQ(u.raw("A7"), "7"); u.set("F1", "1/31/2027"); u.wb.fill(u.a, {0, 5, 0, 5}, {0, 5, 2, 5}); EQ(u.get("F2"), "2/1/2027");
    u.set("H1", "=A1*$B$1"); u.wb.fill(u.a, {0, 7, 0, 7}, {0, 7, 2, 7}); EQ(u.in("H3"), "=A3*$B$1");
    // Sort
    T s;
    s.set("A1", "b"); s.set("B1", "=LEN(A1)*2"); s.set("A2", "ccc"); s.set("B2", "=LEN(A2)*3"); s.set("A4", "aa"); s.set("B4", "=LEN(A4)*4");
    s.wb.sortRange(s.a, {0, 0, 3, 1}, 0, true); EQ(s.get("A1"), "aa"); EQ(s.in("B1"), "=LEN(A1)*4"); EQ(s.get("A3"), "ccc"); EQ(s.get("A4"), "");
    // Styles
    s.wb.restyle(s.a, {0, 2, kMaxRows - 1, 2}, [](Style& x) { x.format = "0.00"; }); s.set("C9", "2"); EQ(s.get("C9"), "2.00");
    s.wb.restyle(s.a, {8, 2, 8, 2}, [](Style& x) { x.bold = true; }); OK(s.wb.styleAt(s.a, 8, 2).bold && s.wb.styleAt(s.a, 8, 2).format == "0.00"); OK(!s.wb.styleAt(s.a, 9, 2).bold);
    // Find and replace
    s.set("E1", "Red car"); s.set("E2", "red"); EQ(std::to_string(s.wb.find(s.a, "red", false, false).size()), "2"); EQ(std::to_string(s.wb.replaceAll(s.a, "red", "blue", false, false)), "2"); EQ(s.get("E1"), "blue car");
    // Duplicate
    const int d = s.wb.duplicateSheet(s.a); s.set("A1", "zzzz"); EQ(s.get("B1", d), "8"); EQ(s.get("B1"), "16");
}

static void titles() {
    T t;
    Workbook& w = t.wb;
    auto all = [&](int s) { std::string o; for (auto& [c, n] : w.sheet(s)->colTitle) o += colName(c) + "=" + n + ";"; return o; };
    t.set("B1", "5"); t.set("D1", "=SUM(B:B)");
    w.setColumnTitle(t.a, 1, "  Unit\nprice "); w.setColumnTitle(t.a, 2, "Größe"); EQ(all(t.a), "B=Unit price;C=Größe;"); EQ(all(t.b), "");
    w.undo(); EQ(all(t.a), "B=Unit price;"); w.redo(); w.setColumnTitle(t.a, 2, "Größe"); w.undo(); EQ(all(t.a), "B=Unit price;"); w.redo();
    w.insertLines(t.a, false, 1, 1); EQ(all(t.a), "C=Unit price;D=Größe;"); EQ(t.in("E1"), "=SUM(C:C)"); w.deleteLines(t.a, false, 2, 1); EQ(all(t.a), "C=Größe;"); w.undo(); w.undo(); EQ(all(t.a), "B=Unit price;C=Größe;");
    w.insertLines(t.a, true, 0, 3); EQ(all(t.a), "B=Unit price;C=Größe;"); w.undo();
    w.moveCells(t.a, {0, 1, kMaxRows - 1, 1}, t.a, 0, 5); EQ(all(t.a), "C=Größe;F=Unit price;"); EQ(t.in("D1"), "=SUM(F:F)"); w.undo(); w.moveCells(t.a, {0, 1, kMaxRows - 1, 2}, t.a, 0, 2); EQ(all(t.a), "C=Unit price;D=Größe;"); w.undo();
    w.moveCells(t.a, {0, 1, 0, 1}, t.a, 0, 5); EQ(all(t.a), "B=Unit price;C=Größe;"); w.undo(); w.moveCells(t.a, {0, 1, kMaxRows - 1, 1}, t.b, 0, 0); EQ(all(t.b), "A=Unit price;"); EQ(all(t.a), "C=Größe;"); w.undo();
    EQ(all(w.duplicateSheet(t.a)), "B=Unit price;C=Größe;"); w.setColumnTitle(t.a, 2, " "); EQ(all(t.a), "B=Unit price;"); w.undo();
    w.setSize(t.a, false, 1, 1, 150);
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cells-tests";
    fs::create_directories(dir);
    const std::string p = (dir / "titles.cells").string(), old = (dir / "old.cells").string();
    std::string err;
    fs::remove(p); fs::remove(old);
    OK(w.create(p, &err)); OK(w.saveCopy(old, &err));
    { Workbook v; OK(v.open(old, &err)); EQ(v.sheet(t.a)->colTitle.at(2), "Größe"); OK(v.sheet(t.a)->colSize.at(1) == 150 && v.sheet(t.a)->colTitle.at(1) == "Unit price"); v.setColumnTitle(t.a, 1, ""); OK(v.flush(&err)); }
    // A file from before columns had titles
    if (sqlite3* db = nullptr; sqlite3_open(old.c_str(), &db) == SQLITE_OK) { OK(sqlite3_exec(db, "ALTER TABLE axis DROP COLUMN title", nullptr, nullptr, nullptr) == SQLITE_OK); sqlite3_close(db); }
    { Workbook v; OK(v.open(old, &err)); EQ(err, ""); OK(v.sheet(t.a)->colTitle.empty() && v.sheet(t.a)->colSize.at(1) == 150); v.setColumnTitle(t.a, 0, "New"); OK(v.flush(&err)); EQ(err, ""); }
    { Workbook v; OK(v.open(old, &err)); EQ(v.sheet(t.a)->colTitle.at(0), "New"); OK(v.sheet(t.a)->colSize.at(1) == 150); }
    fs::remove(old);
}

static void abouts() {
    T t;
    Workbook& w = t.wb;
    auto all = [&](int s) { std::string o; for (auto& [c, n] : w.sheet(s)->colAbout) o += colName(c) + "=" + n + ";"; return o; };
    t.set("B1", "5");
    w.setColumnAbout(t.a, 1, "  In euros\r\nbefore\ttax\x01 "); w.setColumnAbout(t.a, 2, "Größe"); EQ(all(t.a), "B=In euros\nbefore tax;C=Größe;"); EQ(columnAbout(w, t.a, 2), "Größe"); EQ(columnAbout(w, t.a, 3), "");
    w.undo(); EQ(all(t.a), "B=In euros\nbefore tax;"); w.redo(); w.setColumnAbout(t.a, 2, " Größe"); w.undo(); EQ(all(t.a), "B=In euros\nbefore tax;"); w.redo();  // the same again is no step
    w.insertLines(t.a, false, 1, 1); EQ(all(t.a), "C=In euros\nbefore tax;D=Größe;"); w.deleteLines(t.a, false, 2, 1); EQ(all(t.a), "C=Größe;"); w.undo(); w.undo();
    w.moveCells(t.a, {0, 1, kMaxRows - 1, 1}, t.b, 0, 0); EQ(all(t.b), "A=In euros\nbefore tax;"); EQ(all(t.a), "C=Größe;"); w.undo();
    w.moveCells(t.a, {0, 1, 0, 1}, t.a, 0, 5); EQ(all(t.a), "B=In euros\nbefore tax;C=Größe;"); w.undo();
    EQ(all(w.duplicateSheet(t.a)), "B=In euros\nbefore tax;C=Größe;"); w.undo();
    std::string lots; for (int i = 0; i < kMaxAbout + 5; ++i) lots += "é";
    EQ(std::to_string(toU32(cleanAbout(lots)).size()), std::to_string(kMaxAbout));
    EQ(std::to_string(columnsInUse(w, t.a)), "3");
    // Forms show it under the question, unless the question has its own words
    const Form f = defaultForm(w, t.a); EQ(std::to_string(f.items.size()), "2"); EQ(questionHelp(w, t.a, f.items[1]), "Größe");
    FormItem q = f.items[1]; q.help = "How big?"; EQ(questionHelp(w, t.a, q), "How big?");
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cells-tests";
    fs::create_directories(dir);
    const std::string p = (dir / "abouts.cells").string();
    auto has = [&] { sqlite3* db = nullptr; bool y = false; if (sqlite3_open(p.c_str(), &db) == SQLITE_OK) y = sqlite3_exec(db, "SELECT about FROM axis LIMIT 0", nullptr, nullptr, nullptr) == SQLITE_OK; sqlite3_close(db); return y; };
    std::string err;
    fs::remove(p);
    { Workbook v; const int s = v.order().empty() ? v.addSheet("One") : v.order()[0]; v.setColumnTitle(s, 0, "Name"); OK(v.create(p, &err)); EQ(err, ""); }
    OK(!has());  // the place for descriptions comes with the first one, as in a file from an older version
    { Workbook v; OK(v.open(p, &err)); const int s = v.order()[0]; EQ(v.sheet(s)->colTitle.at(0), "Name"); v.setColumnAbout(s, 0, "Who\nor what"); v.setColumnAbout(s, 4, "Later"); OK(v.flush(&err)); EQ(err, ""); }
    OK(has());
    { Workbook v; OK(v.open(p, &err)); const int s = v.order()[0]; EQ(v.sheet(s)->colAbout.at(0), "Who\nor what"); EQ(v.sheet(s)->colAbout.at(4), "Later"); EQ(v.sheet(s)->colTitle.at(0), "Name"); v.setColumnAbout(s, 0, ""); OK(v.flush(&err)); }
    { Workbook v; OK(v.open(p, &err)); EQ(std::to_string(v.sheet(v.order()[0])->colAbout.size()), "1"); }
    fs::remove(p);
}

static void views() {
    T t;
    Workbook& w = t.wb;
    const int a = t.a;
    const char* rows[][5] = {{"Task", "Status", "Hours", "Due", "Owner"}, {"Paint", "Open", "3", "5/1/2026", "Ann"}, {"Sand", "done", "1.5", "5/3/2026", "Bo"}, {"Buy paint", "Open", "10", "5/3/2026", ""}, {"Clean", "", "2", "", "Ann"},
        {"", "", "", "", ""}, {"Wax", "Done", "2", "6/1/2026", "Cy"}, {"Repair", "Open", "", "4/9/2026", "ann"}};
    for (int r = 0; r < 8; ++r) for (int c = 0; c < 5; ++c) if (*rows[r][c]) w.setInput(a, r, c, rows[r][c]);
    std::set<std::string> closed;
    std::set<int> keep;
    // Rows as numbers, group headings as [label count]
    auto show = [&](const View& v) {
        w.setView(a, v);
        const Arrangement x = arrange(w, a, keep, closed);
        std::string o;
        if (!x.on) return std::string("off");
        for (int l : x.lines) { if (l < 0 && ~l >= kSummaryLine) continue; if (!o.empty()) o += ' '; if (l >= 0) o += std::to_string(l + 1); else { auto& g = x.groups[~l]; o += std::string(g.level, '>') + "[" + (g.label.empty() ? "-" : g.label) + " " + std::to_string(g.count) + (g.open ? "]" : " closed]"); } }
        for (int l = 0; l < x.header + int(x.lines.size()) + 3; ++l) { const int r = x.rowOf(l); if ((r < 0) != (x.groupAt(l) || x.summaryAt(l)) || (x.groupAt(l) && x.summaryAt(l)) || (r >= 0 && x.lineOf(r) != l)) o += " BAD LINE " + std::to_string(l); }
        return o;
    };
    auto one = [&](int c, Match m, const std::string& v = {}) { return show({true, {{c, m, v}}, {}, {}}); };
    EQ(std::to_string(guessNames(w, a).rows), "1"); OK(guessNames(w, a).sure); w.setNameRows(a, 1); EQ(columnTitle(w, a, 1), "Status"); EQ(std::to_string(columnsInUse(w, a)), "5");
    OK(columnKind(w, a, 0) == ColumnKind::Text && columnKind(w, a, 2) == ColumnKind::Number && columnKind(w, a, 3) == ColumnKind::Date);
    { std::string o; for (auto& c : columnChoices(w, a, 4)) o += c + ";"; EQ(o, "Ann;Bo;Cy;"); }
    EQ(one(0, Match::Contains, "PAINT"), "2 4"); EQ(one(0, Match::NotContains, "paint"), "3 5 7 8"); EQ(one(1, Match::Is, " done "), "3 7"); EQ(one(1, Match::IsNot, "Done"), "2 4 5 8");
    EQ(one(1, Match::AnyOf, "done\nother"), "3 7"); EQ(one(1, Match::NoneOf, "Done\nOpen"), "5"); EQ(one(4, Match::Empty), "4"); EQ(one(4, Match::NotEmpty), "2 3 5 7 8");
    EQ(one(2, Match::Greater, "2"), "2 4"); EQ(one(2, Match::AtLeast, "2"), "2 4 5 7"); EQ(one(2, Match::Less, "2"), "3"); EQ(one(2, Match::AtMost, "2"), "3 5 7"); EQ(one(2, Match::Is, "2.0"), "5 7"); EQ(one(2, Match::Greater, "x"), "");
    EQ(one(3, Match::Is, "2026-05-03"), "3 4"); EQ(one(3, Match::Less, "5/3/2026"), "2 8"); EQ(one(3, Match::AtMost, "5/3/2026"), "2 3 4 8"); EQ(one(3, Match::Greater, "5/3/2026"), "7");
    EQ(one(0, Match::Greater, "Paint"), "3 7 8");
    // Unfinished rules change nothing
    EQ(one(0, Match::Contains, " "), "off"); EQ(show({false, {{0, Match::Contains, ""}, {1, Match::Is, "Done"}}, {}, {}}), "3 7");
    EQ(show({true, {{1, Match::Is, "open"}, {2, Match::NotEmpty, ""}}, {}, {}}), "2 4"); EQ(show({false, {{1, Match::Is, "done"}, {2, Match::Greater, "5"}}, {}, {}}), "3 4 7");
    EQ(show({true, {{1, Match::Is, "open"}}, {{false, {{4, Match::Is, "Ann"}, {2, Match::Is, "10"}}}}, {}}), "2 4 8"); EQ(show({false, {{1, Match::Empty, ""}}, {{true, {{1, Match::Is, "Open"}, {4, Match::Is, "ann"}}}}, {}}), "2 5 8");
    keep = {4}; EQ(one(1, Match::Is, "done"), "3 5 7"); keep.clear();
    // Groups
    EQ(show({true, {}, {}, {{1, false}}}), "[done 2] 3 7 [Open 3] 2 4 8 [- 1] 5"); EQ(show({true, {}, {}, {{1, true}}}), "[Open 3] 2 4 8 [done 2] 3 7 [- 1] 5");
    EQ(show({true, {}, {}, {{1, false}, {4, false}}}), "[done 2] >[Bo 1] 3 >[Cy 1] 7 [Open 3] >[Ann 2] 2 8 >[- 1] 4 [- 1] >[Ann 1] 5");
    EQ(show({true, {{2, Match::NotEmpty, ""}}, {}, {{2, true}}}), "[10 1] 4 [3 1] 2 [2 2] 5 7 [1.5 1] 3"); EQ(show({true, {}, {}, {{3, false}}}), "[4/9/2026 1] 8 [5/1/2026 1] 2 [5/3/2026 2] 3 4 [6/1/2026 1] 7 [- 1] 5");
    const View two{true, {}, {}, {{1, false}, {4, false}}};
    closed = {"1:done\n", "1:open\n4:ann\n"}; EQ(show(two), "[done 2 closed] [Open 3] >[Ann 2 closed] >[- 1] 4 [- 1] >[Ann 1] 5");
    keep = {7}; EQ(show(two), "[done 2 closed] [Open 3] >[Ann 2] 2 8 >[- 1] 4 [- 1] >[Ann 1] 5"); EQ(std::to_string(closed.size()), "1"); keep.clear();
    closed = {"1:done\n", "1:open\n", "1:\n"}; EQ(show(two), "[done 2 closed] [Open 3 closed] [- 1 closed]"); closed.clear();
    // Colors: one for each value, the same under a filter, until the person picks another
    auto colors = [&](const View& v) { show(v); std::string o; for (auto& g : arrange(w, a, keep, closed).groups) { char h[16]; std::snprintf(h, sizeof h, "%06X%s ", unsigned(g.color), g.picked ? "*" : ""); o += (g.label.empty() ? "-" : g.label) + "=" + h; } return o; };
    View by{true, {}, {}, {{1, false}}};
    EQ(colors(by), "done=F2802B Open=2D7FF9 -=8A94A0 ");
    by.conditions = {{0, Match::Is, "Sand"}}; EQ(colors(by), "done=F2802B "); by.conditions.clear();
    by.setColor(1, "DONE", 0x123456); by.setColor(1, "", 0xE5484D); EQ(colors(by), "done=123456* Open=2D7FF9 -=E5484D* ");
    by.setColor(1, "", -1); by.groupBy = {}; EQ(colors(by), ""); OK(w.sheet(a)->view.empty() && w.sheet(a)->view.colors.size() == 1);  // kept for the next time
    by.groupBy = {{4, false}, {1, false}}; OK(colors(by).find("done=123456*") != std::string::npos);
    w.insertLines(a, false, 0, 1); OK(w.sheet(a)->view.colors[0].col == 2); w.undo(); w.deleteLines(a, false, 1, 1); OK(w.sheet(a)->view.colors.empty()); w.undo();
    { View v = by; v.setSummary(2, Calc::Sum); w.setView(a, v); w.insertLines(a, false, 0, 1); OK(w.sheet(a)->view.summary(3) == Calc::Sum); w.undo(); w.deleteLines(a, false, 2, 1); OK(w.sheet(a)->view.summaries.empty()); w.undo(); w.undo(); }
    // Summaries: each group that shows ends with one, the innermost first
    auto sums = [&](const View& v, int col) {
        w.setView(a, v);
        const Arrangement x = arrange(w, a, keep, closed);
        std::string o;
        for (int l : x.lines) if (l < 0 && ~l >= kSummaryLine) { auto& g = x.groups[~l - kSummaryLine]; const auto s = summarize(w, a, &x.order[g.first], g.count, col, v.summary(col)); o += (o.empty() ? "" : " ") + (g.label.empty() ? "-" : g.label) + "=" + s.text; }
        return o;
    };
    auto calc = [&](int col, Calc c) { View v{true, {}, {}, {{1, false}}}; v.setSummary(col, c); return sums(v, col); };
    // done: 1.5 and 2; Open: 3, 10 and nothing; blank: 2
    EQ(calc(2, Calc::Sum), "done=3.5 Open=13 -=2"); EQ(calc(2, Calc::Average), "done=1.75 Open=6.5 -=2"); EQ(calc(2, Calc::Median), "done=1.75 Open=6.5 -=2"); EQ(calc(2, Calc::Min), "done=1.5 Open=3 -=2");
    EQ(calc(2, Calc::Max), "done=2 Open=10 -=2"); EQ(calc(2, Calc::Spread), "done=0.5 Open=7 -=0"); EQ(calc(2, Calc::Deviation), "done=0.35 Open=4.95 -=");
    EQ(calc(2, Calc::Filled), "done=2 Open=2 -=1"); EQ(calc(2, Calc::Blank), "done=0 Open=1 -=0"); EQ(calc(2, Calc::PercentFilled), "done=100% Open=66.7% -=100%"); EQ(calc(2, Calc::PercentBlank), "done=0% Open=33.3% -=0%");
    EQ(calc(4, Calc::Unique), "done=2 Open=1 -=1"); EQ(calc(4, Calc::Sum), "done= Open= -="); EQ(calc(2, Calc::None), "done= Open= -=");
    EQ(calc(3, Calc::Min), "done=5/3/2026 Open=4/9/2026 -="); EQ(calc(3, Calc::Max), "done=6/1/2026 Open=5/3/2026 -="); EQ(calc(3, Calc::Spread), "done=29 Open=24 -=");
    t.set("C3", "=1/0"); EQ(calc(2, Calc::Sum), "done=#DIV/0! Open=13 -=2"); EQ(calc(2, Calc::Filled), "done=2 Open=2 -=1"); w.undo(); w.undo(); w.undo();
    {
        View v = two; v.setSummary(2, Calc::Sum);
        EQ(sums(v, 2), "Bo=1.5 Cy=2 done=3.5 Ann=3 -=10 Open=13 Ann=2 -=2");
        closed = {"1:done\n", "1:open\n4:ann\n"}; EQ(sums(v, 2), "done=3.5 Ann=3 -=10 Open=13 Ann=2 -=2"); closed = {"1:done\n", "1:open\n", "1:\n"}; EQ(sums(v, 2), "done=3.5 Open=13 -=2"); closed.clear();
        v.conditions = {{4, Match::Is, "Ann"}}; EQ(sums(v, 2), "Ann=3 Open=3 Ann=2 -=2");  // only the rows that match
        v.summaryRow = false; EQ(sums(v, 2), ""); v.conditions = {{0, Match::Is, "nothing"}}; v.summaryRow = true; EQ(sums(v, 2), "");
        v.setSummary(2, Calc::Max); v.setSummary(3, Calc::Min); OK(v.summaries.size() == 2 && v.summary(2) == Calc::Max); v.setSummary(3, Calc::None); OK(v.summaries.size() == 1 && v.summary(3) == Calc::None);
        // The look of the column
        auto typed = [&](Kind k, int decimals, Calc c) { ColumnType y; y.kind = k; NumberLook l; l.decimals = decimals; y.setLook(l); w.setColumnType(a, 2, y); const auto o = calc(2, c); w.undo(); w.undo(); return o; };
        EQ(typed(Kind::Currency, 2, Calc::Sum), "done=$3.50 Open=$13.00 -=$2.00"); EQ(typed(Kind::Currency, 0, Calc::Average), "done=$1.75 Open=$6.50 -=$2"); EQ(typed(Kind::Percent, 0, Calc::Max), "done=200% Open=1,000% -=200%");
        EQ(typed(Kind::Whole, 0, Calc::Average), "done=1.75 Open=6.50 -=2"); EQ(typed(Kind::Whole, 0, Calc::Sum), "done=3.50 Open=13 -=2"); EQ(typed(Kind::Decimal, 3, Calc::Min), "done=1.500 Open=3.000 -=2.000");
        ColumnType box; box.kind = Kind::Checkbox; w.setColumnType(a, 6, box); w.setInput(a, 1, 6, "TRUE"); w.setInput(a, 3, 6, "FALSE");
        EQ(calc(6, Calc::Checked), "done=0 Open=1 -=0"); EQ(calc(6, Calc::Unchecked), "done=2 Open=2 -=1"); EQ(calc(6, Calc::PercentChecked), "done=0% Open=33.3% -=0%");
        for (int i = 0; i < 6; ++i) w.undo();
    }
    // Words for dates
    const double d = serialFromDate(2026, 3, 31);
    auto days = [&](const char* x) { double p, q; if (!dateWords(x, d, p, q)) return std::string("no"); return formatValue(Value::number(p), "m/d/yyyy") + (p == q ? "" : " to " + formatValue(Value::number(q), "m/d/yyyy")); };
    EQ(days("Today"), "3/31/2026"); EQ(days("3 days ago"), "3/28/2026"); EQ(days("one week from now"), "4/7/2026"); EQ(days("one month ago"), "2/28/2026"); EQ(days("the past week"), "3/24/2026 to 3/31/2026"); EQ(days("this week"), "3/29/2026 to 4/4/2026");
    EQ(days("this month"), "3/1/2026 to 3/31/2026"); EQ(days("the next year"), "3/31/2026 to 3/31/2027"); EQ(days("this year"), "1/1/2026 to 12/31/2026"); EQ(days("soon"), "no"); EQ(days("last month"), "2/1/2026 to 2/28/2026"); EQ(days("last week"), "3/22/2026 to 3/28/2026"); EQ(days("last year"), "1/1/2025 to 12/31/2025"); EQ(days("this quarter"), "1/1/2026 to 3/31/2026"); EQ(days("last quarter"), "10/1/2025 to 12/31/2025"); EQ(days("9 lives from now"), "no"); EQ(days("one s ago"), "no"); EQ(days(""), "no");
    t.set("D5", "=TODAY()-3"); EQ(one(3, Match::Within, "the past week"), "5"); EQ(one(3, Match::Is, "3 days ago"), "5"); w.undo(); w.undo(); w.undo();
    // Sorting: blanks last either way, equal rows in the order of the sheet, inside the groups
    auto sorted = [&](std::vector<SortBy> l, View v = {}) { v.sortBy = std::move(l); return show(v); };
    EQ(sorted({{2, false}}), "3 5 7 2 4 8"); EQ(sorted({{2, true}}), "4 2 5 7 3 8"); EQ(sorted({{1, false}, {2, true}}), "7 3 4 2 8 5"); EQ(sorted({{3, true}, {0, false}}), "7 4 3 2 8 5"); EQ(sorted({{0, false}}), "4 5 2 8 3 7"); EQ(sorted({{9, true}}), "2 3 4 5 7 8");
    EQ(sorted({{2, true}}, {true, {{1, Match::Is, "open"}}, {}, {}}), "4 2 8"); EQ(sorted({{2, true}}, {true, {}, {}, {{1, false}}}), "[done 2] 7 3 [Open 3] 4 2 8 [- 1] 5"); EQ(sorted({{2, true}}, {true, {}, {}, {{1, true}, {4, false}}}), "[Open 3] >[Ann 2] 2 8 >[- 1] 4 [done 2] >[Bo 1] 3 >[Cy 1] 7 [- 1] >[Ann 1] 5");
    OK(!w.sheet(a)->view.empty()); EQ(t.get("A2"), "Paint");  // nothing moved
    { ColumnType y; y.kind = Kind::Select; for (auto* o : {"Open", "Done"}) y.add(o); w.setColumnType(a, 1, y); EQ(sorted({{1, false}}), "2 4 8 3 7 5"); w.undo(); w.undo(); }
    { ColumnType y; y.kind = Kind::Checkbox; w.setColumnType(a, 6, y); w.setInput(a, 2, 6, "TRUE"); w.setInput(a, 3, 6, "FALSE"); EQ(sorted({{6, false}}), "2 4 5 7 8 3"); for (int i = 0; i < 4; ++i) w.undo(); }
    w.setView(a, {true, {}, {}, {}, {}, {}, true, {{2, true}, {4, false}, {-1, false}}}); w.insertLines(a, false, 0, 1); OK((w.sheet(a)->view.sortBy == std::vector<SortBy>{{3, true}, {5, false}})); w.undo();
    w.deleteLines(a, false, 2, 1); OK((w.sheet(a)->view.sortBy == std::vector<SortBy>{{3, false}})); w.undo(); w.undo();
    // Undo, columns that move, and copies
    auto cols = [&](int s) { const View& v = w.sheet(s)->view; std::string o = std::to_string(w.sheet(s)->nameRows) + ":"; for (auto& c : v.conditions) o += colName(c.col); o += '|'; for (auto& g : v.sets) for (auto& c : g.conditions) o += colName(c.col); o += '|'; for (auto& g : v.groupBy) o += colName(g.col); return o; };
    const View full{false, {{1, Match::Is, "Open"}, {3, Match::Within, "this year"}}, {{true, {{4, Match::AnyOf, "Ann\nBo"}, {2, Match::Empty, ""}}}}, {{1, true}, {4, false}}, {{1, "it's open", 0x00FF7F}, {4, "", 0}}, {{2, Calc::Average}, {0, Calc::Unique}}, false, {{3, true}, {0, false}}};
    w.setView(a, full); EQ(cols(a), "1:BD|EC|BE"); w.setView(a, {}); EQ(cols(a), "1:||"); w.undo(); EQ(cols(a), "1:BD|EC|BE");
    w.insertLines(a, false, 2, 1); EQ(cols(a), "1:BE|FD|BF"); w.undo(); w.deleteLines(a, false, 1, 1); EQ(cols(a), "1:C|DB|D"); w.undo();
    w.insertLines(a, true, 0, 2); EQ(cols(a), "3:BD|EC|BE"); w.undo(); w.insertLines(a, true, 1, 2); EQ(cols(a), "1:BD|EC|BE"); w.undo(); w.deleteLines(a, true, 0, 1); EQ(cols(a), "0:BD|EC|BE"); w.undo();
    w.moveCells(a, {0, 1, kMaxRows - 1, 1}, a, 0, 3); EQ(cols(a), "1:D|EC|DE"); w.undo(); w.moveCells(a, {0, 1, kMaxRows - 1, 1}, t.b, 0, 0); EQ(cols(a), "1:D|EC|E"); w.undo();
    EQ(cols(w.duplicateSheet(a)), "1:BD|EC|BE"); w.undo();
    // Copying and filling rows that aren't next to each other
    t.set("G2", "=C2*2"); t.set("G4", "=C4*2"); w.copyRows(a, {1, 3}, 2, 6, t.b, {0, 5}, 0); EQ(t.in("E1", t.b), "=A1*2"); EQ(t.get("E6", t.b), "20"); EQ(t.get("A2", t.b), ""); w.undo();
    w.copyRows(a, {1, 3}, 2, 6, a, {3, 1}, 2, true); EQ(t.in("G2"), "20"); EQ(t.in("G4"), "6"); EQ(t.get("C2"), "10"); w.undo();
    w.fill(a, {0, 6, 0, 6}, {0, 6, 2, 6}, {1, 3, 7}); EQ(t.in("G8"), "=C8*2"); EQ(t.in("G4"), "=C4*2"); EQ(t.in("G3"), ""); w.undo();
    // Saved with the file, and an older file gets the tables when it needs them
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cells-tests";
    fs::create_directories(dir);
    const std::string p = (dir / "views.cells").string();
    std::string err;
    fs::remove(p);
    w.setView(a, {}); OK(w.create(p, &err)); OK(w.flush(&err));
    auto tables = [&] { int n = 0; if (sqlite3* db = nullptr; sqlite3_open(p.c_str(), &db) == SQLITE_OK) { sqlite3_exec(db, "SELECT 1 FROM sqlite_master WHERE name LIKE 'view%'", [](void* x, int, char**, char**) { ++*static_cast<int*>(x); return 0; }, &n, nullptr); sqlite3_close(db); } return std::to_string(n); };
    w.saveAs((dir / "views2.cells").string(), &err); EQ(tables(), "0");
    { Workbook v; OK(v.open(p, &err)); OK(v.sheet(a)->view.empty()); v.setView(a, full); OK(v.flush(&err)); EQ(err, ""); }
    EQ(tables(), "2");
    { Workbook v; OK(v.open(p, &err)); OK(v.sheet(a)->view == full); OK(v.sheet(t.b)->view.empty()); View only; only.colors = full.colors; only.summaries = full.summaries; v.setView(a, only); OK(v.flush(&err)); }
    { Workbook v; OK(v.open(p, &err)); OK(v.sheet(a)->view.empty() && v.sheet(a)->view.colors == full.colors && v.sheet(a)->view.summaries == full.summaries && v.sheet(a)->view.summaryRow); v.setView(a, {}); OK(v.flush(&err)); }
    { Workbook v; OK(v.open(p, &err)); OK(v.sheet(a)->view.empty()); v.setView(a, full); v.removeSheet(a); OK(v.flush(&err)); EQ(err, ""); }
    { Workbook v; OK(v.open(p, &err)); OK(!v.sheet(a)); }
    fs::remove(p);
}

static void scripts() {
    T t;
    const std::string tax = "cells.defineFunction({name:'MYTAX',description:'Sales tax',params:[{name:'amount',type:'number'},{name:'rate',type:'number',default:0.08}],run(amount,rate){return amount*rate;}});";
    t.wb.setScripts({{0, "MYTAX", tax}});
    F("=MYTAX(100)", "8"); F("=mytax(100,0.1)+1", "11"); F("=MYTAX()", "#VALUE!"); F("=MYTAX(\"x\")", "#VALUE!"); F("=MYTAX(1/0)", "#DIV/0!"); F("=MYTAX(1,2,3)", "#VALUE!");
    t.set("A1", "50"); t.set("A2", "=MYTAX(A1)"); t.set("A1", "200"); EQ(t.raw("A2"), "16");
    auto list = t.wb.scripts();
    list[0].source = "cells.defineFunction({name:'MYTAX',params:['x'],run:x=>x*2});"; t.wb.setScripts(list); EQ(t.raw("A2"), "400"); t.wb.undo(); EQ(t.raw("A2"), "16");
    list.push_back({0, "more", "function f(r){return r.flat().filter(x=>typeof x==='number').length}\ncells.defineFunction({name:'NUMS',params:[{name:'r',type:'range'}],run:f});"
        "cells.defineFunction({name:'BUILTIN',params:['r'],run:r=>cells.call('SUM',r)});cells.defineFunction({name:'FOREVER',params:[],run(){for(;;);}});cells.defineFunction({name:'HUGE',params:[],run(){let a=[];for(;;)a.push('x'.repeat(1e6)+a.length);}});"
        "cells.defineFunction({name:'DEEP',params:[],run(){const f=()=>f()+1;return f();}});\ncells.defineFunction({name:'THROWS',params:[],run(){\nthrow new Error('no rate');}});"
        "cells.defineFunction({name:'WHAT',params:[],run(){return [typeof std,typeof os,typeof require,typeof process,typeof fetch,typeof XMLHttpRequest].join()}});cells.defineFunction({name:'NOTHING',params:[],run(){}});"});
    t.wb.engine().setLimits(200, 64);
    t.wb.setScripts(list);
    F("=NUMS(A1:B3)", "2"); F("=BUILTIN(A1:A2)", "600"); F("=THROWS()", "#ERROR!"); EQ(t.wb.valueAt(t.a, 99, 25).str(), "Error: no rate (line 4)");
    F("=FOREVER()", "#ERROR!"); OK(t.wb.valueAt(t.a, 99, 25).str().find("took longer") != std::string::npos); F("=HUGE()", "#ERROR!"); std::cout << "  memory: " << t.wb.valueAt(t.a, 99, 25).str() << "\n"; F("=DEEP()", "#ERROR!"); F("=MYTAX(100)", "200"); F("=NOTHING()", "#ERROR!");
    F("=WHAT()", "undefined,undefined,undefined,undefined,undefined,undefined");
    ScriptEngine e;
    EQ(e.load("x", "cells.defineFunction({name:'SUM',run(){}})", false).substr(0, 41), "TypeError: SUM is already a built-in name"); EQ(e.load("x", "cells.defineFunction({name:'TAX1',run(){}})", false).substr(0, 34), "TypeError: TAX1 looks like a cell,"); OK(!e.load("x", "let a = ;", false).empty()); std::cout << "  syntax: " << e.load("x", "let b = 1;\nlet a = ;", false) << "\n";
}

static void files() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cells-tests";
    fs::remove_all(dir); fs::create_directories(dir);
    const std::string p = (dir / "a.cells").string(), q = (dir / "b.cells").string();
    std::string err;
    int a, b;
    {
        Workbook w;
        OK(w.create(p, &err));
        a = w.order()[0]; b = w.addSheet("Other one");
        w.setInput(b, 4, 1, "42"); w.setInput(a, 0, 0, "='Other one'!B5*2"); w.setInput(a, 1, 0, "héllo \"x\""); w.setInput(a, 2, 0, "$5.50"); w.setInput(a, 3, 0, "=1/0"); w.setInput(a, 4, 0, "TRUE");
        w.restyle(a, {0, 0, 0, 0}, [](Style& s) { s.bold = true; s.fill = 0xFF0000; }); w.setSize(a, false, 2, 3, 200); w.setFreeze(a, 1, 1); w.restyle(a, {0, 5, kMaxRows - 1, 5}, [](Style& s) { s.italic = true; });
        w.setScripts({{0, "DOUBLE", "cells.defineFunction({name:'DOUBLE',params:['x'],run:x=>x*2})"}}); w.setInput(a, 5, 0, "=DOUBLE(21)"); w.renameSheet(b, "Ünï", nullptr);
        OK(w.flush(&err)); EQ(err, "");
        Workbook again; OK(!again.open(p, &err)); EQ(err, "This workbook is already open in another window.");
        OK(w.saveCopy(q, &err));
    }
    {
        Workbook w;
        w.setScriptsAllowed(false);
        OK(w.open(q, &err)); EQ(err, "");
        EQ(w.inputText(a, 0, 0), "='Ünï'!B5*2" == w.inputText(a, 0, 0) ? "='Ünï'!B5*2" : "=Ünï!B5*2"); EQ(w.display(a, 0, 0), "84"); EQ(w.display(a, 1, 0), "héllo \"x\""); EQ(w.display(a, 2, 0), "$5.50"); EQ(w.display(a, 3, 0), "#DIV/0!"); EQ(w.display(a, 4, 0), "TRUE");
        OK(w.styleAt(a, 0, 0).bold && w.styleAt(a, 0, 0).fill == 0xFF0000 && w.styleAt(a, 77, 5).italic); OK(w.sheet(a)->colSize.at(3) == 200 && w.sheet(a)->freezeRows == 1);
        EQ(w.display(a, 5, 0), "42");  // functions are off, so the saved value stays
        w.recalcAll(); EQ(w.display(a, 5, 0), "42"); w.setInput(a, 6, 0, "=A6+1"); EQ(w.display(a, 6, 0), "43");
        w.setScriptsAllowed(true); EQ(w.display(a, 5, 0), "42"); w.setInput(a, 5, 0, "=DOUBLE(4)"); EQ(w.display(a, 6, 0), "9");
        w.removeSheet(b); OK(w.flush(&err));
    }
    {
        Workbook w; OK(w.open(q, &err)); EQ(w.display(a, 0, 0), "#REF!"); const int c = w.addSheet("New"); OK(c != b); EQ(w.display(a, 0, 0), "#REF!"); OK(w.flush(&err));
    }
    { FILE* f = fopen((dir / "junk.cells").string().c_str(), "w"); fputs("not a database at all, just some text that is long enough to look at.....................................................................", f); fclose(f); }
    { Workbook w; OK(!w.open((dir / "junk.cells").string(), &err)); EQ(err, "This isn't a Cells workbook."); OK(!w.open((dir / "missing.cells").string(), &err)); }
}

static void borders() {
    Workbook w; const int s = w.addSheet("B");
    auto show = [&](int r, int c) { std::string o; for (Side e : {Top, Right, Bottom, Left}) { const Line l = w.lineAt(s, r, c, e); o += l ? std::string(kLineNames[int(l.kind)]) + " " : "- "; } return o; };
    auto own = [&](int r, int c) { return std::to_string(w.styleAt(s, r, c).borders.mask()); };
    const Line thin{LineKind::Thin}, thick{LineKind::Thick, 0xFF0000}, twice{LineKind::Double};
    w.setBorders(s, {{1, 1, 3, 3}}, BorderChange::outside(thick));
    EQ(show(1, 1), "thick - - thick "); EQ(show(2, 2), "- - - - "); EQ(show(3, 3), "- thick thick - "); EQ(show(0, 1), "- - thick - "); EQ(own(0, 1), "0");
    BorderChange in; in.insideH = in.insideV = thin;
    w.setBorders(s, {{1, 1, 3, 3}}, in);
    EQ(show(2, 2), "thin thin thin thin "); EQ(show(1, 1), "thick thin thin thick ");
    // An edge belongs to both cells: the neighbor can change it and take it away
    BorderChange b; b.bottom = twice; w.setBorders(s, {{0, 1, 0, 3}}, b);
    EQ(show(1, 2), "double thin thin thin "); EQ(own(1, 2), "14");
    w.setBorders(s, {{0, 0, 0, 5}}, BorderChange::none());
    EQ(show(1, 2), "- thin thin thin "); w.undo(); w.undo(); EQ(show(1, 2), "thick thin thin thin ");
    BorderChange st = w.bordersOf(s, {{1, 1, 3, 3}}); OK(st.top && *st.top == thick && st.insideH && *st.insideH == thin && st.down && !*st.down);
    st = w.bordersOf(s, {{1, 1, 4, 3}}); OK(st.bottom && !*st.bottom && !st.insideH && !st.left && st.top);
    // With hidden rows between them, blocks count as one
    w.setBorders(s, {{10, 0, 11, 1}, {15, 0, 15, 1}}, BorderChange::outside(thin));
    EQ(own(10, 0), "9"); EQ(own(11, 0), "8"); EQ(own(15, 0), "12"); EQ(own(13, 0), "0");
    // Whole columns and rows keep one style, and only their first cell has the outer line
    w.setBorders(s, {{0, 7, kMaxRows - 1, 8}}, BorderChange::outside(thin));
    EQ(own(0, 7), "9"); EQ(own(500, 7), "8"); EQ(own(500, 8), "2"); OK(w.sheet(s)->colRowBound(7) < 200);
    w.setBorders(s, {{0, 7, kMaxRows - 1, 8}}, in); EQ(own(0, 7), "15"); EQ(own(900, 7), "15"); EQ(own(900, 8), "15");
    w.setBorders(s, {{0, 7, kMaxRows - 1, 8}}, BorderChange::none()); EQ(own(0, 7), "0"); EQ(own(900, 8), "0");
    w.setBorders(s, {{30, 0, 31, kMaxCols - 1}}, BorderChange::all(thin)); EQ(own(30, 900), "15"); EQ(own(31, 0), "15");
    w.setBorders(s, {{0, 0, kMaxRows - 1, kMaxCols - 1}}, BorderChange::none()); EQ(own(30, 900), "0"); EQ(own(3, 3), "0"); w.undo();
    // One cell of a formatted column or row can go back to plain, and stays so in the file
    w.restyle(s, {0, 12, kMaxRows - 1, 12}, [](Style& z) { z.bold = true; }); w.setBorders(s, {{0, 12, kMaxRows - 1, 12}}, BorderChange::all(thin));
    w.restyle(s, {60, 12, 60, 12}, [](Style& z) { z = Style(); }); EQ(own(60, 12), "0"); OK(!w.styleAt(s, 60, 12).bold && w.styleAt(s, 61, 12).bold);
    OK(styleFromJson(styleToJson(w.styleAt(s, 60, 12))).plain);
    // Diagonals share one look
    BorderChange d; d.down = thin; w.setBorders(s, {{40, 0, 40, 0}}, d); d = {}; d.up = thick; w.setBorders(s, {{40, 0, 40, 0}}, d);
    const Borders x = w.styleAt(s, 40, 0).borders; OK(x.down && x.up && x.diagonal == thick);
    d = {}; d.up = d.down = Line{}; w.setBorders(s, {{40, 0, 40, 0}}, d); OK(!w.styleAt(s, 40, 0).borders.any());
    // Saving. Plain lines look as they did before 0.9
    Style y; y.borders.side[Top] = thin; EQ(styleToJson(y), "{\"borders\":1}"); OK(styleFromJson("{\"borders\":5}").borders.mask() == 5);
    y.borders = x; y.borders.side[Left] = twice; EQ(styleToJson(y), "{\"borders\":8,\"lines\":\"0,-1;0,-1;0,-1;7,-1;13,16711680;3\"}"); OK(styleFromJson(styleToJson(y)) == y);
    for (const char* bad : {"", "1", "99,0;0,-1;0,-1;0,-1;0,-1;0", "1,-1;0,-1;0,-1;0,-1;0,-1;9", "1,-1;;;;"}) { Borders z; OK(!bordersFromText(bad, z)); }
    // Sorting moves cells but not their borders
    for (int r = 0; r < 3; ++r) w.setInput(s, 50 + r, 0, std::to_string(3 - r));
    w.restyle(s, {50, 0, 50, 0}, [](Style& z) { z.bold = true; });
    w.setBorders(s, {{50, 0, 52, 0}}, BorderChange::outside(twice));
    w.sortRange(s, {50, 0, 52, 0}, 0, true);
    EQ(w.display(s, 50, 0), "1"); OK(w.styleAt(s, 52, 0).bold && !w.styleAt(s, 50, 0).bold); EQ(own(50, 0), "11"); EQ(own(51, 0), "10"); EQ(own(52, 0), "14");
}
static void excel(const std::string& data) {
    std::string err;
    {   // 475 formulas that LibreOffice worked out, covering most functions
        Workbook v; ImportReport n;
        OK(importExcel(data + "/answers.xlsx", v, n, &err, false)); EQ(std::to_string(n.formulas), "475"); OK(n.saved);
        if (n.fixedCount || n.differsCount) EQ(n.text(v), "");
    }
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cells-tests";
    fs::create_directories(dir);
    // Ahead of w, so that it goes after w has closed it: Windows doesn't delete a file that is open
    struct Gone { fs::path p; ~Gone() { std::error_code ec; fs::remove(p, ec); } } second{dir / "imported2.cells"};
    Workbook w;
    ImportReport r;
    OK(importExcel(data + "/orders.xlsx", w, r, &err, false)); EQ(err, "");
    EQ(std::to_string(w.order().size()), "3");
    if (w.order().size() != 3) return;
    const int a = w.order()[0], b = w.order()[1];
    auto at = [&](const char* c) { return findRefs(c)[0].range; };
    auto show = [&](const char* c, int s) { return w.display(s, at(c).r0, at(c).c0); };
    auto in = [&](const char* c, int s) { return w.inputText(s, at(c).r0, at(c).c0); };
    auto st = [&](const char* c) { return w.styleAt(a, at(c).r0, at(c).c0); };
    EQ(w.sheetName(b), "Q1 & Q2"); EQ(show("A2", a), "Apple & pear"); EQ(show("A3", a), "Rich text"); EQ(show("A4", a), "two\nlines"); EQ(show("F8", a), "007"); EQ(in("F8", a), "'007"); EQ(show("G8", a), "inline"); EQ(show("D8", a), "TRUE"); EQ(show("E8", a), "#N/A");
    // Table columns, names and shared formulas turn into cells
    EQ(in("D3", a), "=$B3*$C3"); EQ(in("F4", a), "=B4*C4"); EQ(in("A7", a), "=SUM($D$2:$D$4)"); EQ(in("C7", a), "=SUM($D$2:$D$4)"); EQ(in("D7", a), "=C7*Lists!$A$1"); EQ(in("E7", a), "=D7+1.4"); EQ(in("A2", b), "=Orders!A7*0.5"); EQ(in("B2", b), "=Orders!$D$5");
    EQ(show("F7", a), "Apple & pear"); EQ(show("D2", b), "27"); EQ(show("B10", a), "26");
    // What Cells can't work out keeps Excel's value, and what builds on it still works
    EQ(in("B9", a), "6.02"); EQ(in("C9", a), "=B9*2"); EQ(in("D9", a), "5"); EQ(show("D10", a), "5"); EQ(in("D5", a), "=SUBTOTAL(109, $D$2:$D$4)");
    // Formulas that fill several cells, and older ones that use one cell of a range
    EQ(in("A10", a), "=SORT(C2:C4)"); EQ(show("A12", a), "10"); OK(w.filledBy(a, 11, 0) == key(a, 9, 0)); EQ(in("C10", a), "=@INDEX(B2:C4, 2, 0)"); EQ(in("H3", a), "=@B2:B4*@C2:C4"); EQ(in("A13", a), "=LET(n, B2, n*2)"); EQ(in("B13", a), "=SUM({1,2;3,4})"); EQ(in("C13", a), "=SUM(A10#)"); EQ(show("C13", a), "15"); EQ(in("D13", a), "1.5"); EQ(show("D14", a), "11"); OK(!w.filledBy(a, 13, 3)); EQ(show("F13", a), "135");
    EQ(std::to_string(r.fixedCount), "3"); EQ(std::to_string(r.differsCount), "1"); if (!r.differs.empty()) EQ(r.differs[0].detail, "Excel had 99, Cells gets 2");
    EQ(std::to_string(r.formulas), "35"); OK(r.text(w).find("GETPIVOTDATA (1)") != std::string::npos); OK(r.text(w).find("1 chart\n") != std::string::npos); OK(r.text(w).find("now shows: Lists.") != std::string::npos);
    // Looks
    EQ(show("A8", a), "1/1/2024"); EQ(show("B8", a), "123-45-6789"); EQ(show("C8", a), "1/2"); EQ(show("B2", a), "$1.50");
    EQ(styleToJson(st("A1")), "{\"size\":14,\"bold\":true,\"wrap\":true,\"color\":16777215,\"fill\":3102103,\"align\":2,\"valign\":2}"); EQ(styleToJson(st("A2")), "{}"); EQ(st("D5").font, "Georgia"); EQ(bordersToText(st("D5").borders), "1,-1;0,-1;7,-1;0,-1;0,-1;0"); EQ(st("Z99").format, "\"$\"#,##0.00");
    const Sheet* s = w.sheet(a);
    EQ(std::to_string(s->freezeRows) + std::to_string(s->freezeCols), "11"); EQ(std::to_string(s->rowSize.at(0)), "60"); EQ(std::to_string(s->rowSize.at(10)), "0"); EQ(std::to_string(s->colSize.at(2)), "0"); EQ(std::to_string(s->colSize.at(0)), "153");
    // It saves and opens like any other workbook
    const std::string p = (dir / "imported.cells").string();
    fs::remove(p);
    OK(w.create(p, &err)); OK(!w.canUndo()); OK(w.flush(&err)); EQ(err, "");
    OK(w.saveAs(second.p.string(), &err));
    { Workbook v; OK(v.open(p, &err)); EQ(v.display(a, 6, 3), "2.6"); v.setInput(a, 1, 1, "2.5"); EQ(v.display(a, 6, 0), "36"); EQ(v.styleAt(a, 98, 25).format, "\"$\"#,##0.00"); }
    fs::remove(p);
    // Files that aren't what they seem
    auto bad = [&](const std::string& name, const std::string& bytes) {
        const std::string q = (dir / name).string();
        if (std::FILE* f = std::fopen(q.c_str(), "wb")) { std::fwrite(bytes.data(), 1, bytes.size(), f); std::fclose(f); }
        Workbook v; ImportReport n; std::string e;
        const bool ok = importExcel(q, v, n, &e);
        fs::remove(q);
        return ok ? std::string("(accepted)") : e;
    };
    EQ(bad("a.xlsx", "hello"), "This file is damaged, or isn't an Excel workbook."); EQ(bad("b.xlsx", ""), "This file is damaged, or isn't an Excel workbook.");
    OK(bad("c.xls", "\xD0\xCF\x11\xE0 old").rfind("This is an older Excel file (.xls).", 0) == 0);
    std::string full;
    if (std::FILE* f = std::fopen((data + "/orders.xlsx").c_str(), "rb")) { char c[4096]; for (size_t n; (n = std::fread(c, 1, sizeof c, f)) > 0;) full.append(c, n); std::fclose(f); }
    OK(bad("d.xlsx", full.substr(0, full.size() / 2)) != "(accepted)");
    // Damage anywhere must never crash it
    unsigned seed = 7;
    for (int i = 0; i < 300; ++i) { std::string m = full; for (int k = 0; k < 3; ++k) { seed = seed * 1103515245 + 12345; m[(seed >> 8) % m.size()] = char(seed >> 24); } bad("e.xlsx", m); }
}

static void types() {
    T t;
    Workbook& w = t.wb;
    // Reading and tidying values
    EQ(tidyPhone("5551234567", kPhoneFormats[0]), "(555) 123-4567"); EQ(tidyPhone("1-555-123-4567 ext. 12", kPhoneFormats[1]), "+1 555-123-4567 x12"); EQ(tidyPhone("555.1234", kPhoneFormats[0]), "555-1234");
    EQ(tidyPhone("+44 20 7946 0958", kPhoneFormats[0]), "+44 20 7946 0958"); EQ(tidyPhone("call me", kPhoneFormats[0]), "call me"); EQ(tidyPhone("(555)1234567", kPhoneFormats[2]), "555.123.4567"); EQ(tidyPhone("0123456789", kPhoneFormats[0]), "0123456789");
    EQ(linkOf(Kind::Email, " ann@example.com "), "mailto:ann@example.com"); for (auto* x : {"ann", "ann@", "@b.co", "a@b", "a b@c.de", "a@b.co?bcc=x@y.zz", "a@b@c.de", "a@.com"}) EQ(linkOf(Kind::Email, x), "");
    EQ(linkOf(Kind::Url, "example.com/a?b=1"), "https://example.com/a?b=1"); EQ(linkOf(Kind::Url, "http://localhost:80/x"), "http://localhost:80/x"); EQ(linkOf(Kind::Url, "https://a.org/?u=http://b.c"), "https://a.org/?u=http://b.c");
    for (auto* x : {"javascript:alert(1)", "file:///etc/passwd", "hello", "ftp://a.com", "https://", "a b.com", "//x.com", "data:text/html,x", "user@site.com"}) EQ(linkOf(Kind::Url, x), "");
    ColumnType m; m.kind = Kind::MultiSelect; m.add("Red"); m.add("Smith, Ann"); m.add("Blue");
    EQ(ColumnType::join(m.parts("smith, ann,red , New one,red")), "Smith, Ann, Red, New one"); OK(m.options[0].color == kGroupColors[0] && m.options[2].color == kGroupColors[2] && m.nextColor() == kGroupColors[3]);
    // Turning a column into a select
    const char* rows[] = {"Status", "Open", "Done", " open ", "", "Waiting"};
    for (int r = 0; r < 6; ++r) w.setInput(t.a, r, 0, rows[r]);
    w.setInput(t.a, 0, 1, "Nr"); for (int r = 1; r < 6; ++r) w.setInput(t.a, r, 1, std::to_string(r));
    EQ(std::to_string(guessNames(w, t.a).rows), "1"); OK(!guessNames(w, t.a).sure); w.setNameRows(t.a, 1);
    ColumnType s = w.suggestType(t.a, 0, Kind::Select);
    OK(s.options.size() == 3 && s.options[0].name == "Open" && s.options[2].name == "Waiting");
    EQ(std::to_string(w.setColumnType(t.a, 0, s)), "0"); EQ(t.raw("A4"), "Open"); EQ(t.raw("A1"), "Status"); OK(!w.typeAt(t.a, 0, 0) && w.typeAt(t.a, 1, 0));
    t.set("A5", "dOnE"); EQ(t.raw("A5"), "Done"); t.set("A7", "Later"); OK(w.typeAt(t.a, 1, 0)->options.size() == 4); w.undo(); OK(w.typeAt(t.a, 1, 0)->options.size() == 3 && t.raw("A7").empty());
    // Sorting follows the options, not the alphabet
    w.sortRange(t.a, {1, 0, 5, 1}, 0, true); EQ(t.raw("A2") + t.raw("A3") + t.raw("A4") + t.raw("A5") + t.raw("A6"), "OpenOpenDoneDoneWaiting"); w.undo();
    // A new name reaches the cells. An option that goes leaves them alone, and doesn't come back when they move
    s.options[0].name = "To do"; s.options.pop_back(); EQ(std::to_string(w.setColumnType(t.a, 0, s, {{"Open", "To do"}})), "1"); EQ(t.raw("A2") + t.raw("A6"), "To doWaiting");
    w.sortRange(t.a, {1, 0, 5, 1}, 1, false); EQ(t.raw("A2"), "Waiting"); OK(w.typeAt(t.a, 1, 0)->options.size() == 2); w.undo();
    // Filters and groups
    View v; v.groupBy = {{0, false}}; w.setView(t.a, v);
    std::set<std::string> closed; auto a = arrange(w, t.a, {}, closed); OK(a.groups.size() == 3 && a.groups[0].label == "To do" && a.groups[0].color == s.options[0].color && a.groups[1].label == "Done"); 
    EQ(columnChoices(w, t.a, 0)[2], "Waiting"); w.setView(t.a, {});
    // Rows and columns that move
    w.insertLines(t.a, true, 0, 2); OK(w.sheet(t.a)->nameRows == 3); w.insertLines(t.a, false, 0, 1); OK(w.sheet(t.a)->colType.count(1) && !w.sheet(t.a)->colType.count(0)); w.undo(); w.undo(); w.deleteLines(t.a, false, 0, 1); OK(w.sheet(t.a)->colType.empty()); w.undo();
    // Multiple select
    w.setInput(t.a, 1, 2, "Red, Blue"); w.setInput(t.a, 2, 2, "blue"); s = w.suggestType(t.a, 2, Kind::MultiSelect); OK(s.options.size() == 2); w.setColumnType(t.a, 2, s);
    t.set("C4", "blue,green,Blue"); EQ(t.raw("C4"), "Blue, green"); v = {}; v.conditions = {{2, Match::AnyOf, "red\ngreen"}}; w.setView(t.a, v); a = arrange(w, t.a, {}, closed); OK(a.matching == 2); w.setView(t.a, {});
    // Check boxes: an empty one isn't checked
    t.set("D2", "yes"); t.set("D3", "no"); t.set("D4", "1"); t.set("D5", "maybe"); s = {}; s.kind = Kind::Checkbox; EQ(std::to_string(w.setColumnType(t.a, 3, s)), "1"); EQ(t.raw("D2") + t.raw("D3") + t.raw("D4") + t.raw("D5"), "TRUEFALSETRUEmaybe"); EQ(t.f("=COUNTIF(D2:D9,TRUE)"), "2");
    w.clear(t.a, {199, 0, 199, 25}); w.clear(t.a, {99, 25, 99, 25});
    v = {}; v.conditions = {{3, Match::Is, "FALSE"}}; w.setView(t.a, v); a = arrange(w, t.a, {}, closed); EQ(std::to_string(a.matching), "2"); w.setView(t.a, {}); OK(columnKind(w, t.a, 3) == ColumnKind::Bool);
    // Dates
    t.set("E2", "1/5/2027"); t.set("E3", "5"); t.set("E4", "soon"); s = w.suggestType(t.a, 4, Kind::Date); EQ(s.format, "m/d/yyyy"); s.format = "yyyy-mm-dd"; EQ(std::to_string(w.setColumnType(t.a, 4, s)), "1"); EQ(t.get("E2"), "2027-01-05");
    t.set("E5", "tomorrow"); EQ(t.f("=E5-TODAY()"), "1"); t.set("E6", "Jan 9, 2027"); EQ(t.get("E6"), "2027-01-09"); t.set("E7", "12"); EQ(t.get("E7"), "12"); OK(!w.typeAt(t.a, 6, 4)->fits(w.valueAt(t.a, 6, 4)));
    t.set("H1", "46000"); w.copyCells(t.a, {0, 7, 0, 7}, t.a, 7, 4); EQ(t.get("E8"), "2025-12-09");
    // Phone, email and web addresses are text, so nothing turns into a number
    t.set("F2", "5551234567"); t.set("F3", "555 987 6543"); s = w.suggestType(t.a, 5, Kind::Phone); w.setColumnType(t.a, 5, s); EQ(t.raw("F2") + t.raw("F3"), "(555) 123-4567(555) 987-6543"); t.set("F4", "0123456789"); EQ(t.raw("F4"), "0123456789"); EQ(t.in("F4"), "0123456789");
    s.format = kPhoneFormats[2]; w.setColumnType(t.a, 5, s); EQ(t.raw("F2"), "555.123.4567"); t.set("F5", "=F2"); EQ(t.raw("F5"), "555.123.4567");
    s = {}; s.kind = Kind::Email; w.setColumnType(t.a, 6, s); t.set("G2", " ann@example.com"); EQ(t.raw("G2"), "ann@example.com"); t.set("G3", "'=x"); EQ(t.in("G3"), "'=x"); EQ(t.raw("G3"), "=x");
    // One line of text, kept as typed
    t.set("K2", "42"); t.set("K7", "$5"); s = {}; s.kind = Kind::Text; Cell two; two.value = Value::text("a\r\nb \nc"); w.setCell(t.a, 2, 10, two); EQ(std::to_string(w.setColumnType(t.a, 10, s)), "0");
    OK(w.valueAt(t.a, 1, 10).isText()); EQ(t.raw("K2") + t.raw("K7") + t.raw("K3"), "42$5a b c"); for (auto* k : {"007", "1/2", "TRUE", "50%", " x"}) { t.set("K4", k); OK(w.valueAt(t.a, 3, 10).isText()); EQ(t.raw("K4"), k); EQ(t.in("K4"), k); }
    t.set("K5", "=1+2"); EQ(t.raw("K5"), "3"); t.set("K6", "'=x"); EQ(t.raw("K6"), "=x"); EQ(t.in("K6"), "'=x"); OK(columnKind(w, t.a, 10) == ColumnKind::Text);
    // Formatted text
    const std::string rich = "<h2>Plan</h2><p>Call <b>Ann &amp; Bo</b></p><ul><li>one</li><li>two</li></ul>", plain = "Plan\nCall Ann & Bo\none\ntwo"; EQ(richToPlain(rich), plain);
    s = {}; s.kind = Kind::LongText; w.setColumnType(t.a, 7, s); Cell x; x.value = Value::text(plain); x.rich = std::make_shared<const std::string>(rich); w.setCell(t.a, 2, 7, x); EQ(t.f("=LEN(H3)"), std::to_string(plain.size()));
    OK(w.replaceAll(t.a, "Bo", "<Cy>", true, false) == 1); EQ(*w.sheet(t.a)->at(2, 7).rich, "<h2>Plan</h2><p>Call <b>Ann &amp; &lt;Cy&gt;</b></p><ul><li>one</li><li>two</li></ul>"); w.undo(); EQ(*w.sheet(t.a)->at(2, 7).rich, rich);
    OK(w.replaceAll(t.a, "Call Ann", "Ask Ann", true, false) == 1); OK(!w.sheet(t.a)->at(2, 7).rich); w.undo();
    // All of it is in the file, also in one from an older version
    namespace fs = std::filesystem; const auto dir = fs::temp_directory_path() / "cells-tests"; fs::create_directories(dir); const std::string p = (dir / "types.cells").string(); fs::remove(p); std::string err;
    { Workbook o; OK(o.create(p, &err)); OK(o.flush(&err)); }
    { sqlite3* db; sqlite3_open(p.c_str(), &db); int n = 1; sqlite3_exec(db, "SELECT rich FROM cell; ", nullptr, nullptr, nullptr) == SQLITE_OK ? n = 1 : n = 0; OK(n == 0); sqlite3_close(db); }
    { Workbook o; OK(o.open(p, &err)); const int id = o.order()[0]; o.setCell(id, 2, 7, x); for (auto& [c, ty] : w.sheet(t.a)->colType) o.setColumnType(id, c, ty); OK(o.flush(&err)); EQ(err, ""); }
    { Workbook o; OK(o.open(p, &err)); const int id = o.order()[0]; OK(o.sheet(id)->colType == w.sheet(t.a)->colType); OK(o.sheet(id)->at(2, 7).rich && *o.sheet(id)->at(2, 7).rich == rich);
      ColumnType any; o.setColumnType(id, 0, any); o.setInput(id, 2, 7, "new"); OK(o.flush(&err)); EQ(err, ""); }
    { Workbook o; OK(o.open(p, &err)); const int id = o.order()[0]; OK(!o.sheet(id)->colType.count(0) && o.sheet(id)->colType.count(2)); OK(!o.sheet(id)->at(2, 7).rich && valueToText(o.valueAt(id, 2, 7)) == "new"); }
}

static void numbersAndLinks() {
    T t;
    Workbook& w = t.wb;
    auto make = [](Kind k, NumberLook l) { ColumnType c; c.kind = k; c.setLook(l); return c; };
    auto n = [](size_t x) { return std::to_string(x); };
    // The settings survive the trip through the number format
    for (Kind k : {Kind::Currency, Kind::Percent, Kind::Whole, Kind::Decimal}) for (int d : {0, 1, 2, 7}) for (auto* sym : {"$", "\u20AC", "CHF", "R$", ""}) for (int neg = 0; neg < 4; ++neg) for (bool commas : {false, true}) {
        const bool money = k == Kind::Currency;
        const NumberLook l{money ? sym : "", k == Kind::Whole ? 0 : d, money ? Negative(neg) : Negative::Minus, commas};
        ColumnType c = make(k, l);
        OK(c.look() == l); const ColumnType was = c; c.tidy(); OK(c == was);
    }
    auto shown = [&](NumberLook l, double v, bool* red = nullptr) { return formatValue(Value::number(v), make(Kind::Currency, l).format, red); };
    bool red = false;
    EQ(shown({}, 1234.5), "$1,234.50"); EQ(shown({}, -1234.5), "-$1,234.50"); EQ(shown({"$", 2, Negative::Brackets}, -5, &red), "($5.00)"); OK(!red); EQ(shown({"$", 0, Negative::RedMinus}, -5, &red), "-$5"); OK(red);
    red = false; EQ(shown({"\u20AC", 1, Negative::RedBrackets, false}, -1234.5, &red), "(\u20AC1234.5)"); OK(red); red = false; shown({"$", 1, Negative::RedBrackets}, 5, &red); OK(!red); EQ(shown({"CHF", 2}, 5), "CHF 5.00"); EQ(shown({"\";[Red]", 2}, 5), "[Red]5.00");
    w.setNameRows(t.a, 1); w.setNameRows(t.b, 1);
    // Currency
    const char* money[] = {"Price", "$5", "-3.456", "\u20AC1,200", "(7)", "soon", "1/5/2027", "5 kr"};
    for (int r = 0; r < 8; ++r) w.setInput(t.a, r, 0, std::string(r ? "'" : "") + money[r]);
    EQ(n(w.setColumnType(t.a, 0, make(Kind::Currency, {"kr", 2, Negative::Brackets}))), "2"); EQ(t.raw("A2") + " " + t.raw("A3") + " " + t.raw("A4") + " " + t.raw("A5") + " " + t.raw("A6") + " " + t.raw("A7") + " " + t.raw("A8"), "5 -3.456 1200 -7 soon 1/5/2027 5");
    EQ(t.get("A3"), "(kr 3.46)"); t.set("A9", "kr 12.5"); EQ(t.get("A9"), "kr 12.50"); EQ(t.in("A9"), "12.5"); t.set("A10", "=A9*2"); EQ(t.get("A10"), "kr 25.00"); OK(columnKind(w, t.a, 0) == ColumnKind::Number);
    t.set("B2", "=SUM(A9:A10)"); EQ(t.get("B2"), "kr 37.50");
    w.undo(); w.undo(); w.undo(); w.undo(); EQ(t.get("A2"), "$5"); w.redo();
    EQ(w.suggestType(t.a, 0, Kind::Currency).look().symbol, "kr"); t.set("C2", "$1,000"); OK(w.suggestType(t.a, 2, Kind::Currency).look() == NumberLook({"$", 0}));
    // Percent
    t.set("D2", "45"); t.set("D3", "12.5%"); w.setColumnType(t.a, 3, make(Kind::Percent, {"", 1, Negative::Minus, false})); EQ(t.get("D2") + t.get("D3"), "4500.0%12.5%"); t.set("D4", "45"); EQ(t.raw("D4"), "0.45"); EQ(t.get("D4"), "45.0%"); EQ(t.in("D4"), "45%"); t.set("D5", "7.25%"); EQ(t.raw("D5"), "0.0725"); t.set("D6", "=1/8"); EQ(t.get("D6"), "12.5%");
    // Whole and decimal numbers. One that isn't whole shows what it really is
    t.set("E2", "3"); t.set("E3", "3.7"); t.set("E4", "12,500"); EQ(n(w.setColumnType(t.a, 4, make(Kind::Whole, {"", 2}))), "1"); EQ(t.get("E2") + " " + t.get("E3") + " " + t.get("E4"), "3 3.7 12,500"); t.set("E5", "yes"); EQ(t.get("E5"), "yes"); OK(!w.typeAt(t.a, 4, 4)->fits(w.valueAt(t.a, 4, 4)));
    t.set("F2", "3"); w.setColumnType(t.a, 5, make(Kind::Decimal, {"", 3, Negative::Minus, false})); EQ(t.get("F2"), "3.000"); t.set("F3", "1234.56789"); EQ(t.get("F3"), "1234.568"); EQ(t.raw("F3"), "1234.56789");

    // Links
    const char* clients[][3] = {{"Client", "City", "No"}, {"River Cafe", "Austin", "101"}, {"Smith, Ann", "Boston", "102"}, {"Oak Dental", "Austin", "103"}};
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 3; ++c) w.setInput(t.b, r, c, clients[r][c]);
    EQ(n(w.names(t.b)->list.size()), "3"); EQ(n(w.sheet(t.b)->primary), "0");
    const char* jobs[] = {"Client", "river cafe", "Smith, Ann,Oak dental", "Nobody", ""};
    for (int r = 0; r < 5; ++r) w.setInput(t.a, r, 7, jobs[r]);
    ColumnType l = w.suggestType(t.a, 7, Kind::Link); EQ(n(l.target), n(t.b)); l.many = true;
    EQ(n(w.setColumnType(t.a, 7, l)), "1"); EQ(t.raw("H2"), "River Cafe"); EQ(t.raw("H3"), "Smith, Ann, Oak Dental"); auto parts = w.linkParts(l, t.raw("H3")); OK(parts.size() == 2 && parts[0].row == 2 && parts[1].row == 3); OK(w.linkParts(l, "Nobody")[0].row == -1);
    // A new name reaches the links, in one step
    t.set("A2", "River House", t.b); EQ(t.raw("H2"), "River House"); w.undo(); EQ(t.raw("H2"), "River Cafe"); w.redo(); EQ(t.raw("H2"), "River House"); t.set("A2", "river house", t.b); EQ(t.raw("H2"), "river house"); t.set("A2", "River Cafe", t.b);
    // Sorting, new rows and new columns there change nothing here
    const std::string before = t.raw("H2") + t.raw("H3");
    w.sortRange(t.b, {1, 0, 3, 2}, 0, false); EQ(t.raw("H2") + t.raw("H3"), before); w.undo(); w.insertLines(t.b, true, 2, 1); EQ(t.raw("H2") + t.raw("H3"), before); w.undo(); w.insertLines(t.b, false, 0, 1); EQ(n(w.sheet(t.b)->primary), "1"); EQ(t.raw("H2") + t.raw("H3"), before); OK(w.linkParts(l, "River Cafe")[0].row == 1); w.undo();
    w.deleteLines(t.b, true, 1, 1); EQ(t.raw("H2") + t.raw("H3"), before); OK(w.linkParts(l, "River Cafe")[0].row == -1); w.undo(); OK(w.linkParts(l, "River Cafe")[0].row == 1);
    // Another primary column: links show the same rows by their new names, and numbers stay numbers
    w.setPrimary(t.b, 2); EQ(t.raw("H2") + " " + t.raw("H3"), "101 102, 103"); OK(w.valueAt(t.a, 1, 7).isNumber()); EQ(t.get("H2"), "101"); EQ(t.f("=VLOOKUP(H2,'Q1 Sales'!C1:C4,1,FALSE)"), "101"); w.undo(); w.undo(); EQ(t.raw("H2") + t.raw("H3"), before); w.setPrimary(t.b, 2); t.set("H5", "103"); OK(w.valueAt(t.a, 4, 7).isNumber()); w.undo(); w.undo();
    w.moveCells(t.b, {0, 0, kMaxRows - 1, 0}, t.b, 0, 4); EQ(n(w.sheet(t.b)->primary), "4"); EQ(t.raw("H2"), "River Cafe"); w.undo();
    // Filters and choices see each link
    std::set<std::string> closed; View v; v.conditions = {{7, Match::AnyOf, "oak dental"}}; w.setView(t.a, v); EQ(n(arrange(w, t.a, {}, closed).matching), "1"); w.setView(t.a, {}); auto ch = columnChoices(w, t.a, 7); OK(std::find(ch.begin(), ch.end(), "Smith, Ann") != ch.end());
    // Links that go on: a name that is itself a link
    const int c = w.addSheet("Notes"); w.setInput(c, 0, 0, "Row"); w.setInput(c, 1, 0, "River Cafe"); ColumnType l2 = l; l2.many = false; l2.target = t.a; w.setPrimary(t.a, 7); w.setColumnType(c, 0, l2); EQ(t.raw("A2", c), "River Cafe"); t.set("A2", "Riverside", t.b); EQ(t.raw("H2"), "Riverside"); EQ(t.raw("A2", c), "Riverside"); w.undo(); EQ(t.raw("A2", c), "River Cafe");
    // New rows, copies and sheets that go
    EQ(n(w.addRow(t.b, "=New")), "4"); EQ(t.raw("A5", t.b), "=New"); w.undo(); w.setColumnType(t.b, 5, [&] { ColumnType s = l; s.target = t.b; return s; }()); const int copy = w.duplicateSheet(t.b); EQ(n(w.sheet(copy)->colType.at(5).target), n(copy)); w.undo();
    w.removeSheet(t.b); EQ(t.raw("H2"), "River Cafe"); OK(w.linkParts(l, "River Cafe")[0].row == -1); w.undo(); OK(w.linkParts(l, "River Cafe")[0].row == 1);
    // In the file
    namespace fs = std::filesystem; const auto dir = fs::temp_directory_path() / "cells-tests"; fs::create_directories(dir); const std::string p = (dir / "links.cells").string(); fs::remove(p); std::string err;
    { Workbook o; OK(o.create(p, &err)); const int a = o.order()[0], b = o.addSheet("Clients"); for (int r = 0; r < 4; ++r) for (int k = 0; k < 3; ++k) o.setInput(b, r, k, clients[r][k]); o.setPrimary(b, 1); for (auto& [k, ty] : w.sheet(t.a)->colType) { ColumnType q = ty; if (q.kind == Kind::Link) q.target = b; o.setColumnType(a, k, q); } OK(o.flush(&err)); EQ(err, ""); }
    { Workbook o; OK(o.open(p, &err)); const int a = o.order()[0], b = o.order()[1]; EQ(n(o.sheet(b)->primary), "1"); OK(o.sheet(a)->colType.at(7).target == b && o.sheet(a)->colType.at(7).many); OK(o.sheet(a)->colType.at(0) == w.sheet(t.a)->colType.at(0)); o.setPrimary(b, 0); OK(o.flush(&err)); }
    { Workbook o; OK(o.open(p, &err)); EQ(n(o.sheet(o.order()[1])->primary), "0"); }
    // Many rows
    Workbook big; const int s = big.order().empty() ? big.addSheet("S") : big.order()[0], u = big.addSheet("U"); big.begin(); for (int r = 0; r < 20000; ++r) { Cell x; x.value = Value::text("Row " + n(r)); big.setCell(s, r, 0, x); big.setCell(u, r, 0, x); } big.commit();
    ColumnType lb; lb.kind = Kind::Link; lb.target = s; big.setColumnType(u, 0, lb); const auto at = std::chrono::steady_clock::now(); big.setInput(s, 5, 0, "Fresh"); const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - at).count(); EQ(valueToText(big.valueAt(u, 5, 0)), "Fresh"); std::cout << "  ms to rename a row that 20,000 cells could link to: " << took << "\n"; OK(took < 1000);
}

// A row of names becomes the column titles
static void rowsToTitles(const std::string& data) {
    auto names = [](const Workbook& w, int s) { std::string o; for (auto& [c, n] : w.sheet(s)->colTitle) o += colName(c) + "=" + n + ";"; return o; };
    T t;
    Workbook& w = t.wb;
    std::string why;
    int kept = 0;
    const char* rows[][3] = {{"Item", "Price", "Kind"}, {"Pen", "2", "Desk"}, {"Cup", "5", "Kitchen"}};
    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) w.setInput(t.a, r, c, rows[r][c]);
    t.set("D2", "=B2*2"); t.set("A1", "=SUM(Budget!B:B)", t.b); t.set("A2", "=VLOOKUP(\"Cup\",Budget!A1:B3,2,FALSE)", t.b); t.set("A3", "=RAND()+NOW()", t.b); t.set("A4", "=A3+1", t.b);
    // The first row is like any other: it sorts, filters and takes the type of its column
    { View v; v.conditions = {{0, Match::Contains, "e"}}; w.setView(t.a, v); std::set<std::string> closed; const auto a = arrange(w, t.a, {}, closed); EQ(std::to_string(a.header) + " " + std::to_string(a.matching) + " of " + std::to_string(a.total), "0 2 of 3"); w.undo(); }
    { ColumnType s = w.suggestType(t.a, 2, Kind::Select); EQ(std::to_string(s.options.size()), "3"); w.setColumnType(t.a, 2, s); OK(w.typeAt(t.a, 0, 2)); w.undo(); }
    EQ(columnTitle(w, t.a, 0), ""); EQ(columnLabel(w, t.a, 1), "B"); EQ(std::to_string(w.names(t.a)->list.size()), "3");
    w.setFreeze(t.a, 1, 1); w.setColumnTitle(t.a, 1, "Cost");
    const uint64_t before = w.lastChange();
    OK(w.rowToTitles(t.a, 0, &why, &kept)); EQ(why, ""); EQ(std::to_string(kept), "1"); EQ(names(w, t.a), "A=Item;B=Cost;C=Kind;"); EQ(t.get("A1"), "Pen"); EQ(t.in("D1"), "=B1*2"); EQ(t.get("A1", t.b) + " " + t.get("A2", t.b), "7 5"); EQ(t.in("A2", t.b), "=VLOOKUP(\"Cup\", Budget!A1:B2, 2, FALSE)");
    EQ(std::to_string(w.sheet(t.a)->freezeRows) + std::to_string(w.sheet(t.a)->freezeCols), "01");
    w.undo(); OK(w.lastChange() == before); EQ(names(w, t.a), "B=Cost;"); EQ(t.get("A1") + t.get("A2"), "ItemPen"); EQ(std::to_string(w.sheet(t.a)->freezeRows), "1"); w.redo(); EQ(t.get("A1"), "Pen"); w.undo();
    // Also as the first thing inside an open step, but not after something else
    w.begin(); OK(w.rowToTitles(t.a, 0, &why)); w.commit(); EQ(t.get("A1"), "Pen"); w.undo(); EQ(t.get("A1"), "Item"); w.begin(); w.setInput(t.a, 9, 9, "x"); OK(!w.rowToTitles(t.a, 0, &why)); w.commit(); w.undo(); EQ(t.get("A1"), "Item");
    // Formulas that need the row keep it, and nothing changes, not even what redo would do
    auto refuse = [&](const std::string& formula, const std::string& want) {
        t.set("C5", formula, t.b); t.set("C6", "1", t.b); w.undo(); const uint64_t was = w.lastChange();
        OK(!w.rowToTitles(t.a, 0, &why)); EQ(why, want); OK(w.lastChange() == was && w.canRedo()); EQ(names(w, t.a), "B=Cost;"); EQ(t.get("A1") + t.get("A2"), "ItemPen"); w.redo(); EQ(t.get("C6", t.b), "1"); w.undo(); w.undo();
    };
    refuse("=Budget!A1", "Row 1 has to stay, because the formula in 'Q1 Sales'!C5 uses it."); refuse("=MATCH(\"Price\",Budget!$A$1:$C$1,0)", "Row 1 has to stay, because the formula in 'Q1 Sales'!C5 uses it.");
    refuse("=COUNTA(Budget!A:A)-1", "Row 1 has to stay, because the formula in 'Q1 Sales'!C5 would give another answer without it."); refuse("=INDIRECT(\"Budget!B2\")", "Row 1 has to stay, because the formula in 'Q1 Sales'!C5 would give another answer without it.");
    t.set("E1", "=1+1"); OK(!w.rowToTitles(t.a, 0, &why)); EQ(why, "E1 holds a formula, and a title can't. Type the name itself there first."); w.undo();
    t.set("E1", std::string(300, 'x')); OK(!w.rowToTitles(t.a, 0, &why)); w.undo(); OK(!w.rowToTitles(t.a, 40, &why)); EQ(why, "Row 41 is empty.");
    // Lower rows: what is above stays, unless it is empty
    w.clear(t.b, {0, 0, 9, 9}); w.setInput(t.a, 0, 3, "Twice");
    OK(w.rowToTitles(t.a, 2, &why)); EQ(names(w, t.a), "A=Cup;B=Cost;C=Kitchen;"); EQ(t.get("A1") + t.get("A2") + t.get("A3"), "ItemPen"); w.undo();
    w.insertLines(t.a, true, 0, 2); OK(w.rowToTitles(t.a, 2, &why)); EQ(t.get("A1"), "Pen"); w.undo(); w.undo();

    // A file from before 0.11 keeps its names on top until the person says what they are. A new one has none
    namespace fs = std::filesystem; const auto dir = fs::temp_directory_path() / "cells-tests"; fs::create_directories(dir); const std::string p = (dir / "names.cells").string(); fs::remove(p); std::string err;
    auto rowsOf = [&](int s) { Workbook v; OK(v.open(p, &err)); return std::to_string(v.sheet(s)->nameRows); };
    auto older = [&](const char* sql) { sqlite3* db = nullptr; OK(sqlite3_open(p.c_str(), &db) == SQLITE_OK && sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK); sqlite3_close(db); };
    w.setColumnTitle(t.a, 1, ""); w.setFreeze(t.a, 0, 0); { ColumnType s; s.kind = Kind::Email; w.setColumnType(t.b, 5, s); }
    OK(w.create(p, &err)); OK(w.flush(&err)); const std::string moved = (dir / "names2.cells").string(); fs::remove(moved); OK(w.saveAs(moved, &err));
    EQ(rowsOf(t.a), "0");
    older("DELETE FROM meta WHERE key='name_rows'"); EQ(rowsOf(t.a), "1"); EQ(rowsOf(t.b), "0");
    older("UPDATE column_type SET header_rows=2"); EQ(rowsOf(t.b), "2");
    { Workbook v; OK(v.open(p, &err)); v.setNameRows(t.b, 0); OK(v.flush(&err)); } EQ(rowsOf(t.a), "1"); EQ(rowsOf(t.b), "0");
    { Workbook v; OK(v.open(p, &err)); OK(v.rowToTitles(t.a, 0, &why)); OK(v.flush(&err)); } EQ(rowsOf(t.a), "0"); { Workbook v; OK(v.open(p, &err)); EQ(names(v, t.a), "A=Item;B=Price;C=Kind;D=Twice;"); EQ(v.display(t.a, 0, 0), "Pen"); }

    // From Excel
    Workbook x; ImportReport r; OK(importExcel(data + "/names.xlsx", x, r, &err)); EQ(err, "");
    auto id = [&](const char* n) { return x.sheetByName(n); };
    auto see = [&](const char* s, const char* c) { const auto g = findRefs(c)[0].range; return x.display(id(s), g.r0, g.c0); };
    { std::string o; for (auto& n : r.titled) o += n + ";"; EQ(o, "Bills;Years;Lower;"); }
    EQ(names(x, id("Bills")), "A=Payee;B=Amount;C=Next Due;D=Twice;"); EQ(see("Bills", "A1") + " " + see("Bills", "D1"), "GitHub 14.56"); EQ(std::to_string(x.sheet(id("Bills"))->freezeRows), "0");
    EQ(see("Summary", "B1") + " " + see("Summary", "B2") + " " + see("Summary", "B3") + " " + see("Summary", "B4") + " " + see("Summary", "B5"), "948.78 900 900 2 Item"); EQ(names(x, id("Summary")), "");
    EQ(names(x, id("Years")), "A=Region;B=2025;C=2026;"); EQ(names(x, id("Lower")), "A=Item;B=Price;"); EQ(see("Lower", "A1") + see("Lower", "B2"), "Pen2");
    for (const char* s : {"Counted", "Named", "Words", "Report", "Numbers"}) EQ(names(x, id(s)), "");
    EQ(see("Counted", "A1") + see("Named", "A1") + see("Report", "A1") + see("Words", "A1"), "ItemItemBudget 2026Ann"); for (int s : x.order()) EQ(std::to_string(x.sheet(s)->nameRows), s == id("Words") ? "1" : "0");
    OK(r.text(x).find("Counted: the names in row 1 didn't become column titles. Row 1 has to stay, because the formula in Summary!B4 would") != std::string::npos);
}

static void rules() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cells-tests"; fs::create_directories(dir);
    const std::string p = (dir / "rules.cells").string(); fs::remove(p);
    std::string err;
    Workbook w; OK(w.create(p, &err));
    const int a = w.order()[0];
    auto type = [](Kind k, Rules r, std::vector<std::string> o = {}) { ColumnType t; t.kind = k; if (t.numeric()) t.setLook({}); for (auto& n : o) t.add(n); t.rules = r; t.tidy(); return t; };
    auto why = [&](const ColumnType& t, const std::string& s) { return w.wrong(t, t.read(s), s).value_or("ok"); };
    const Rules none;
    // Each type has its own
    ColumnType t = type(Kind::Text, {false, false, "2", "4", ""}); EQ(why(t, ""), "ok"); EQ(why(t, "a"), "This needs at least 2 characters."); EQ(why(t, "\u00e4\u00f6\u00fc!"), "ok"); EQ(why(t, "abcde"), "This can have 4 characters at most. It has 5."); EQ(t.rulesText(), "At least 2 characters. At most 4 characters.");
    t = type(Kind::Phone, {true, false, "10", "", "x.com"}); EQ(t.rules.domains, ""); EQ(why(t, "555-1234"), "This needs at least 10 digits."); EQ(why(t, "(555) 123-4567 x12"), "ok"); EQ(why(t, "call me"), "This doesn't look like a phone number."); EQ(why(t, ""), "This needs an answer."); t.rules.loose = true; EQ(why(t, "call me"), "This needs at least 10 digits.");
    t = type(Kind::Email, {false, false, "3", "", "@Example.com; example.org"}); EQ(t.rules.least, ""); EQ(t.rules.domains, "example.com, example.org"); EQ(why(t, "a@example.com"), "ok"); EQ(why(t, "a@mail.EXAMPLE.org"), "ok"); EQ(why(t, "a@badexample.com"), "This has to be at example.com, example.org."); EQ(why(t, "a"), "This doesn't look like an email address."); EQ(t.rulesText(), "Only example.com, example.org.");
    t = type(Kind::Url, {false, false, "", "", "example.com"}); EQ(why(t, "www.example.com/a?b=c.org"), "ok"); EQ(why(t, "https://example.com:80"), "ok"); EQ(why(t, "example.com.bad.org/example.com"), "This has to be at example.com."); t.rules.domains = "a b,nope!"; OK(!t.badRules().empty());
    t = type(Kind::Currency, {false, false, "$5", "1,000", ""}); EQ(why(t, "4.99"), "The smallest is $5."); EQ(why(t, "1000"), "ok"); EQ(why(t, "1000.01"), "The largest is 1,000."); EQ(why(t, "abc"), "This isn't a number.");
    t = type(Kind::Percent, {false, false, "", "50", ""}); EQ(why(t, "50"), "ok"); EQ(why(t, "50.1"), "The largest is 50%."); EQ(t.rulesText(), "Largest: 50%.");
    t = type(Kind::Whole, {false, false, "-3", "", ""}); EQ(why(t, "-4"), "The smallest is -3."); EQ(why(t, "2.5"), "This has to be a whole number.");
    t = type(Kind::Date, {false, false, "1/1/2027", "12/31/2027", ""}); EQ(why(t, "12/31/2026"), "The earliest is 1/1/2027."); EQ(why(t, "12/31/2027 5:00 PM"), "ok"); EQ(why(t, "1/1/2028"), "The latest is 12/31/2027.");
    t = type(Kind::Checkbox, {true, false, "1", "2", ""}); EQ(t.rules.least, ""); EQ(why(t, "no"), "This has to be checked."); EQ(why(t, "yes"), "ok");
    t = type(Kind::MultiSelect, {false, false, "2", "2", ""}, {"A", "B", "C"}); EQ(why(t, "A"), "This needs at least 2 choices."); EQ(why(t, "C, A"), "ok"); EQ(why(t, "A, B, C"), "This can have 2 choices at most. It has 3."); EQ(why(t, "A, D"), "This isn't one of the options.");
    t = type(Kind::Select, {true, false, "1", "", ""}, {"A"}); EQ(t.rules.least, ""); EQ(why(t, ""), "This needs an answer.");
    t = type(Kind::Any, {false, false, "1", "9", ""}); EQ(why(t, "word"), "ok"); EQ(why(t, "10"), "The largest is 9.");
    // Rules that make no sense
    EQ(type(Kind::Whole, {false, false, "much", "", ""}).badRules(), "much isn't a number."); EQ(type(Kind::Whole, {false, false, "9", "1", ""}).badRules(), "The smallest is larger than the largest."); EQ(type(Kind::Date, {false, false, "", "soon", ""}).badRules(), "soon isn't a date."); OK(!type(Kind::Text, {false, false, "2.5", "", ""}).badRules().empty()); EQ(type(Kind::Phone, {false, false, "", "5", ""}).badRules(), "Phone numbers have 7 to 15 digits."); EQ(type(Kind::Text, {true, false, "1", "1", ""}).badRules(), "");
    { ColumnType n = type(Kind::Currency, none); n.takeRules(type(Kind::Whole, {true, false, "1", "2", ""})); OK(n.rules == Rules({true, false, "1", "2", ""})); n = type(Kind::Text, none); n.takeRules(type(Kind::Whole, {true, false, "1", "2", ""})); OK(n.rules == Rules({true, false, "", "", ""})); }
    // In the sheet: cells keep what they hold; empty ones count only in rows in use
    w.setInput(a, 0, 0, "Bolt"); w.setInput(a, 0, 1, "5"); w.setInput(a, 1, 0, "Nut"); w.setInput(a, 2, 1, "500"); w.setInput(a, 4, 2, "x");
    EQ(std::to_string(w.setColumnType(a, 1, type(Kind::Whole, {true, false, "", "100", ""}))), "3"); EQ(w.display(a, 2, 1), "500"); EQ(w.wrongAt(a, 2, 1).value_or("ok"), "The largest is 100."); EQ(w.wrongAt(a, 1, 1).value_or("ok"), "This needs an answer."); EQ(w.wrongAt(a, 3, 1).value_or("ok"), "ok"); EQ(w.wrongAt(a, 0, 1).value_or("ok"), "ok");
    // Without a type, the column still acts as if it had none
    EQ(std::to_string(w.setColumnType(a, 0, type(Kind::Any, {true, false, "", "", ""}))), "2"); OK(!w.typeAt(a, 0, 0) && w.sheet(a)->rulesAt(0, 0)); w.setInput(a, 5, 0, "12"); OK(w.valueAt(a, 5, 0).isNumber()); OK(w.sheet(a)->colType.count(0)); OK(columnKind(w, a, 0) == ColumnKind::Text);
    // Undo, moved columns and the file
    w.undo(); w.undo(); EQ(w.wrongAt(a, 4, 0).value_or("ok"), "ok"); w.redo(); EQ(w.wrongAt(a, 4, 0).value_or("ok"), "This needs an answer.");
    w.insertLines(a, false, 0, 1); EQ(w.wrongAt(a, 2, 2).value_or("ok"), "The largest is 100."); w.undo();
    OK(w.flush(&err)); EQ(err, "");
    { Workbook v; const std::string c = p + "2"; fs::remove(c); OK(w.saveCopy(c, &err)); OK(v.open(c, &err)); OK(v.sheet(a)->colType == w.sheet(a)->colType); EQ(v.wrongAt(a, 2, 1).value_or("ok"), "The largest is 100."); v.setColumnType(a, 0, ColumnType()); OK(!v.sheet(a)->colType.count(0)); }
}
// Forms from 0.14 had rules of their own. They go to the columns, once.
static void formRules() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cells-tests"; fs::create_directories(dir);
    const std::string p = (dir / "oldforms.cells").string(); fs::remove(p);
    std::string err;
    int a, b;
    {
        Workbook w; OK(w.create(p, &err)); a = w.order()[0]; b = w.addSheet("Other");
        for (int r = 0; r < 2; ++r) { w.setInput(a, r, 0, "Saw"); w.setInput(a, r, 1, "10"); w.setInput(b, r, 0, "x"); }
        ColumnType t; t.kind = Kind::Email; w.setColumnType(a, 2, t); t = {}; t.kind = Kind::Checkbox; w.setColumnType(a, 3, t);
        for (int s : {a, b}) w.setForms(s, {defaultForm(w, s)});
        OK(w.flush(&err)); EQ(err, "");
    }
    sqlite3* db = nullptr; sqlite3_open(p.c_str(), &db);
    auto put = [&](int s, int c, const char* extra) { const std::string q = "UPDATE form_item SET json='{" + std::string(extra) + ",' || substr(json, 2) WHERE sheet_id=" + std::to_string(s) + " AND col=" + std::to_string(c); OK(sqlite3_exec(db, q.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK && sqlite3_changes(db) == 1); };
    sqlite3_exec(db, "ALTER TABLE column_type DROP COLUMN rules", nullptr, nullptr, nullptr);
    put(a, 0, "\"required\":true,\"most\":\"5\""); put(a, 1, "\"least\":\"2\",\"most\":\"what\""); put(a, 2, "\"check\":false"); put(a, 3, "\"required\":true"); put(b, 0, "\"required\":true");
    sqlite3_close(db);
    auto text = [](Workbook& w, int s) { std::string o; for (auto& [c, t] : w.sheet(s)->colType) o += std::to_string(c) + " " + kindName(t.kind) + ": " + t.rulesText() + "|"; return o; };
    const std::string all = "0 text: Required. At most 5 characters.|1 any: Smallest: 2.|2 email: Doesn't have to look like an email address.|3 checkbox: Has to be checked.|";
    { Workbook w; OK(w.open(p, &err)); EQ(text(w, a), all); EQ(text(w, b), "0 any: Required.|"); }
    { Workbook w; OK(w.open(p, &err)); EQ(text(w, a), all); ColumnType t; t.kind = Kind::Checkbox; w.setColumnType(a, 3, t); w.setColumnType(b, 0, ColumnType()); OK(w.flush(&err)); EQ(err, ""); }
    { Workbook w; OK(w.open(p, &err)); EQ(text(w, a), all.substr(0, all.find("3 ")) + "3 checkbox: |"); EQ(text(w, b), ""); }  // turned off is off
}
static void forms() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cells-tests"; fs::create_directories(dir);
    const std::string p = (dir / "forms.cells").string(); fs::remove(p);
    std::string err;
    Workbook w; OK(w.create(p, &err));
    const int a = w.order()[0], b = w.addSheet("People");
    const char* names[] = {"Item", "Kind", "Price", "Count", "Total", "Due", "Mail", "Paid", "Owner", "Notes"};
    for (int c = 0; c < 10; ++c) w.setColumnTitle(a, c, names[c]);
    w.setInput(b, 0, 0, "Ann, Jr"); w.setInput(b, 1, 0, "Bo");
    auto kind = [&](int c, Kind k) { ColumnType t; t.kind = k; if (k == Kind::Select) for (auto* o : {"Tool", "Paint", "Other"}) t.add(o); if (k == Kind::Link) { t.target = b; t.many = true; } if (k == Kind::Currency) t.setLook({}); w.setColumnType(a, c, t); };
    kind(1, Kind::Select); kind(2, Kind::Currency); kind(5, Kind::Date); kind(6, Kind::Email); kind(7, Kind::Checkbox); kind(8, Kind::Link); kind(9, Kind::LongText);
    for (int r = 0; r < 2; ++r) { w.setInput(a, r, 0, "Saw"); w.setInput(a, r, 2, "10"); w.setInput(a, r, 3, "2"); w.setInput(a, r, 4, r ? "=C2*D2" : "=C1*D1"); }
    EQ(std::to_string(nextRow(*w.sheet(a))), "2");
    // Everything is asked but the total
    Form f = defaultForm(w, a);
    auto cols = [](const Form& f) { std::string o; for (auto& q : f.items) o += q.section ? "|" : (q.beside ? "+" : " ") + std::to_string(q.col); return o; };
    EQ(cols(f), " 0 1 2 3 5 6 7 8 9"); OK(worksItOut(w, a, 4)); EQ(f.title, "Sheet1"); EQ(questionTitle(w, a, f.items[1]), "Kind");
    Answers x; x[0] = {"=1+1", ""}; x[1] = {"paint", ""}; x[2] = {"$4.50", ""}; x[3] = {"3", ""}; x[5] = {"1/5/2027", ""}; x[7] = {"TRUE", ""}; x[8] = {"Ann, Jr, Bo", ""}; x[9] = {"Hi there", "<p>Hi <b>there</b></p>"};
    EQ(std::to_string(submitForm(w, a, f, x)), "2");
    auto see = [&](int r, int c) { return w.display(a, r, c); };
    EQ(see(2, 0) + ";" + see(2, 1) + ";" + see(2, 2) + ";" + see(2, 4) + ";" + see(2, 5) + ";" + see(2, 8) + ";" + see(2, 9), "=1+1;Paint;$4.50;13.5;1/5/2027;Ann, Jr, Bo;Hi there"); OK(!w.sheet(a)->at(2, 0).formula && w.sheet(a)->at(2, 9).rich);
    EQ(w.inputText(a, 2, 4), "=C3*D3"); w.undo(); EQ(std::to_string(nextRow(*w.sheet(a))), "2"); w.redo(); EQ(see(2, 4), "13.5");
    // A total at the bottom isn't carried on
    w.begin(); w.setInput(a, 3, 4, "=SUM(E1:E3)"); w.commit(); OK(!worksItOut(w, a, 4)); w.undo();
    // What can be wrong
    auto why = [&](FormItem q, const std::string& t) { return problem(w, a, q, {t, ""}).value_or("ok"); };
    auto rule = [&](int c, Rules r) { ColumnType t = formType(w, a, c); t.rules = r; w.setColumnType(a, c, t); };
    FormItem q; q.col = 0; EQ(why(q, ""), "ok"); { ColumnType t; t.kind = Kind::Text; t.rules = {true, false, "2", "3", ""}; w.setColumnType(a, 0, t); } EQ(why(q, "  "), "This needs an answer."); EQ(why(q, "a"), "This needs at least 2 characters."); EQ(why(q, "äöü"), "ok"); EQ(why(q, "abcd"), "This can have 3 characters at most. It has 4.");
    q = {}; q.col = 2; rule(2, {false, false, "5", "$1,000", ""}); EQ(why(q, "abc"), "This isn't a number."); EQ(why(q, "4"), "The smallest is 5."); EQ(why(q, "1000.01"), "The largest is $1,000."); EQ(why(q, "1000"), "ok");
    q = {}; q.col = 6; EQ(why(q, "nope"), "This doesn't look like an email address."); rule(6, {false, true, "", "", ""}); EQ(why(q, "nope"), "ok");
    q = {}; q.col = 7; rule(7, {true, false, "", "", ""}); EQ(why(q, ""), "This has to be checked."); EQ(why(q, "FALSE"), "This has to be checked."); EQ(why(q, "TRUE"), "ok");
    q = {}; q.col = 1; q.only = {"Tool"}; EQ(why(q, "tool"), "ok"); EQ(why(q, "Paint"), "Paint can't be chosen here."); EQ(why(q, "New"), "This isn't one of the options."); q.only = {"gone"}; EQ(why(q, "Paint"), "ok");
    q = {}; q.col = 5; rule(5, {false, false, "1/1/2027", "", ""}); EQ(why(q, "12/31/2026"), "The earliest is 1/1/2027."); EQ(why(q, "today or so"), "This isn't a date.");
    q = {}; q.col = 8; EQ(why(q, "Bo, Cy"), "There is no Cy in People."); EQ(why(q, "Ann, Jr"), "ok"); rule(8, {false, false, "2", "", ""}); EQ(why(q, "Ann, Jr"), "This needs at least 2 choices."); EQ(why(q, "Ann, Jr, Bo"), "ok");
    for (int k = 0; k < 6; ++k) w.undo();
    // Conditions look at the answers before, and an answer that is out of sight doesn't count or get saved
    auto shows = [&](const Form& f, const Answers& x) { std::string o; for (char c : shownItems(w, a, f, x)) o += c ? '1' : '0'; return o; };
    Form g; g.items.resize(5); g.items[0].col = 1; g.items[1].section = true; g.items[1].when.conditions = {{1, Match::Is, "Paint"}}; g.items[2].col = 2; g.items[2].when.conditions = {{9, Match::NotEmpty, ""}}; g.items[3].col = 3; g.items[3].when.conditions = {{2, Match::Greater, "5"}}; g.items[4].col = 0;
    Answers y; EQ(shows(g, y), "10000"); y[1] = {"Paint", ""}; EQ(shows(g, y), "11101"); y[2] = {"6", ""}; EQ(shows(g, y), "11111"); y[1] = {"Tool", ""}; EQ(shows(g, y), "10000"); y[0] = {"Hidden", ""};
    { const int r = submitForm(w, a, g, y); EQ(see(r, 1) + ";" + see(r, 0) + ";" + see(r, 2), "Tool;;"); w.undo(); }
    // Moving questions around
    g.items[3].beside = true; EQ(cols(g), " 1| 2+3 0"); EQ(std::to_string(g.move(4, 2, false)), "2"); EQ(cols(g), " 1| 0 2+3"); g.take(3); EQ(cols(g), " 1| 0 3"); EQ(std::to_string(g.move(0, 4, true)), "3"); EQ(cols(g), "| 0 3+1");
    EQ(std::to_string(g.move(3, 1, true)), "1"); EQ(cols(g), "| 1 0 3");  // nothing stands beside a heading
    // Saved, and following the columns
    Form h = f; h.name = "Orders"; h.about = "<p>Say \"hi\"\n</p>"; h.cover = std::make_shared<const std::string>(std::string("\x89PNG\0x", 6)); h.items[1].only = {"Paint", "Tool"}; h.items[1].start = "Paint"; h.items[1].list = true; h.items[2].beside = true; h.items[2].size = 2;
    h.items[2].when.all = false; h.items[2].when.conditions = {{1, Match::AnyOf, "Paint\nTool"}}; h.items[2].when.sets = {{true, {{0, Match::Contains, "x"}, {1, Match::Is, "paint"}}}}; FormItem sec; sec.section = true; sec.title = "More"; sec.color = 0x2D7FF9; sec.side = true; h.items.insert(h.items.begin() + 4, sec);
    w.setForms(a, {h, g}); OK(w.flush(&err)); EQ(err, "");
    { Workbook v; const std::string c = (dir / "forms2.cells").string(); fs::remove(c); OK(w.saveCopy(c, &err)); OK(v.open(c, &err)); OK(v.sheet(a)->forms.size() == 2 && v.sheet(a)->forms == w.sheet(a)->forms); v.setForms(a, {}); OK(v.flush(&err)); EQ(err, ""); Workbook u; v.saveCopy(c + "x", &err); OK(u.open(c + "x", &err)); OK(u.sheet(a)->forms.empty()); }
    {   // A file from before 0.23: a form that was switched off, or opened a web page, is now like any other
        const std::string c = (dir / "forms3.cells").string(); fs::remove(c); OK(w.saveCopy(c, &err));
        if (sqlite3* db = nullptr; sqlite3_open(c.c_str(), &db) == SQLITE_OK) { OK(sqlite3_exec(db, "UPDATE form SET json = substr(json, 1, length(json) - 1) || ',\"url\":\"https://example.com\",\"closed\":\"Back soon\",\"open\":false,\"again\":false,\"renew\":true,\"printing\":false}'", nullptr, nullptr, nullptr) == SQLITE_OK); sqlite3_close(db); }
        Workbook v; OK(v.open(c, &err)); OK(v.sheet(a)->forms == w.sheet(a)->forms);
        const int r = nextRow(*v.sheet(a)); Answers x; x[0] = {"Late", ""}; EQ(std::to_string(submitForm(v, a, v.sheet(a)->forms[1], x)), std::to_string(r));
    }
    ColumnType t = w.sheet(a)->colType.at(1); t.options[1].name = "Color"; w.setColumnType(a, 1, t, {{"Paint", "Color"}});
    { const Form& n = w.sheet(a)->forms[0]; EQ(n.items[1].only[0] + n.items[1].start + n.items[2].when.conditions[0].value + n.items[2].when.sets[0].conditions[1].value, "ColorColorColor\nToolColor"); }
    w.insertLines(a, false, 0, 1); EQ(cols(w.sheet(a)->forms[0]), " 1 2+3 4| 6 7 8 9 10"); EQ(std::to_string(w.sheet(a)->forms[0].items[2].when.conditions[0].col), "2");
    w.deleteLines(a, false, 2, 1); EQ(cols(w.sheet(a)->forms[0]), " 1 2 3| 5 6 7 8 9"); OK(w.sheet(a)->forms[0].items[1].when.conditions.empty()); w.undo(); w.undo(); w.undo(); OK(w.sheet(a)->forms[0] == h); w.undo(); OK(w.sheet(a)->forms.empty());
    { const int d = w.duplicateSheet(a); OK(w.sheet(d)->forms == w.sheet(a)->forms); }
}

static void speed() {
    using C = std::chrono::steady_clock;
    auto ms = [](C::time_point t) { return std::chrono::duration<double, std::milli>(C::now() - t).count(); };
    namespace fs = std::filesystem;
    const std::string p = (fs::temp_directory_path() / "cells-tests" / "big.cells").string();
    fs::remove(p);
    std::string err;
    int a;
    {
        Workbook w; OK(w.create(p, &err)); a = w.order()[0];
        auto t = C::now(); w.begin();
        for (int r = 0; r < 100000; ++r) for (int c = 0; c < 10; ++c) { Cell x; x.value = Value::number(r + c); w.setCell(a, r, c, x); }
        w.commit(); std::printf("  1,000,000 cells entered: %.0f ms\n", ms(t));
        t = C::now(); w.begin(); w.setInput(a, 0, 10, "=A1*$M$1+B1"); w.fill(a, {0, 10, 0, 10}, {0, 10, 99999, 10}); w.commit(); std::printf("  100,000 formulas entered: %.0f ms\n", ms(t));
        t = C::now(); w.setInput(a, 0, 12, "3"); std::printf("  100,000 formulas recalculated: %.0f ms\n", ms(t)); EQ(valueToText(w.valueAt(a, 99999, 10)), "399997");
        t = C::now(); w.setInput(a, 0, 13, "=N3+1"); w.fill(a, {0, 13, 0, 13}, {0, 13, 99999, 13}); std::printf("  a chain of 100,000 formulas: %.0f ms\n", ms(t));
        t = C::now(); w.setInput(a, 5, 0, "9"); std::printf("  one small edit: %.2f ms\n", ms(t));
        t = C::now(); w.insertLines(a, true, 1, 1); std::printf("  insert a row near the top: %.0f ms\n", ms(t)); EQ(w.inputText(a, 100000, 10), "=A100001*$M$1+B100001");
        t = C::now(); w.undo(); std::printf("  undo that: %.0f ms\n", ms(t));
        t = C::now(); { int n = -1; OK(w.moveColumns(a, 1, 1, 9, &n)); EQ(std::to_string(n), "0"); } std::printf("  move a column: %.0f ms\n", ms(t)); EQ(w.inputText(a, 99999, 10), "=A100000*$M$1+J100000"); w.undo();
        t = C::now(); OK(w.flush(&err)); std::printf("  finish saving in the background: %.0f ms\n", ms(t));
        w.begin(); for (int r = 0; r < 100000; ++r) { Cell x; x.value = Value::text("Option " + std::to_string(r % 150)); w.setCell(a, r, 11, x); } w.commit();
        t = C::now(); const auto st = w.suggestType(a, 11, Kind::Select); EQ(std::to_string(w.setColumnType(a, 11, st)), "0"); std::printf("  100,000 cells made a select: %.0f ms\n", ms(t));
        t = C::now(); w.sortRange(a, {0, 0, 99999, 11}, 11, true); std::printf("  sort by it: %.0f ms\n", ms(t)); w.undo(); w.undo(); w.undo();
    }
    auto t = C::now(); Workbook w; OK(w.open(p, &err)); std::printf("  open it again (1,200,000 cells): %.0f ms\n", ms(t)); EQ(valueToText(w.valueAt(a, 99999, 10)), "399997");
}

static void excelBorders(const std::string& dir) {
    Workbook w; ImportReport r; std::string err;
    OK(importExcel(dir + "/borders.xlsx", w, r, &err, false)); EQ(err, "");
    const int s = w.order()[0];
    for (int k = 1; k < kLineKinds; ++k) {
        const int row = 2 * k - 1;
        const LineKind kind = lineKind(w.display(s, row, 1));
        const Borders& b = w.styleAt(s, row, 1).borders;
        OK(kind == LineKind(k)); for (auto& l : b.side) OK(l.kind == kind);
        EQ(std::to_string(b.side[Top].color), std::to_string(0xB3261E)); EQ(std::to_string(b.side[Bottom].color), "-1"); EQ(std::to_string(b.side[Left].color), "-1"); EQ(std::to_string(b.side[Right].color), std::to_string(0x4F81BD));
    }
    EQ(bordersToText(w.styleAt(s, 1, 3).borders), "0,-1;0,-1;0,-1;0,-1;4,2056132;1"); EQ(bordersToText(w.styleAt(s, 3, 3).borders), "0,-1;0,-1;0,-1;0,-1;13,-1;3"); OK(!w.styleAt(s, 5, 3).borders.any());
}

static void interfaces() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cells-tests"; fs::create_directories(dir);
    const std::string p = (dir / "faces.cells").string(); fs::remove(p);
    std::string err;
    Workbook w; OK(w.create(p, &err));
    const int a = w.order()[0], b = w.addSheet("Other");
    const char* names[] = {"Task", "Status", "Start", "End", "Hours", "Double", "Notes"};
    for (int c = 0; c < 7; ++c) w.setColumnTitle(a, c, names[c]);
    const char* rows[][7] = {{"Paint", "Open", "1/30/2027", "2/2/2027", "3", "=E1*2", "Two coats"}, {"Sand", "Done", "1/5/2027 9:30", "1/1/2027", "10", "=E2*2", ""}, {"Wax", "Open", "", "", "", "", "paint first"}, {"Oil", "", "1/5/2027", "", "1", "=E4*2", ""}};
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 7; ++c) if (*rows[r][c]) w.setInput(a, r, c, rows[r][c]);
    ColumnType t; t.kind = Kind::Select; t.add("Open"); t.add("Done"); w.setColumnType(a, 1, t);
    t = {}; t.kind = Kind::Date; t.format = "m/d/yyyy h:mm"; w.setColumnType(a, 2, t); t.format = "m/d/yyyy"; w.setColumnType(a, 3, t);
    t = {}; t.kind = Kind::LongText; w.setColumnType(a, 6, t);
    w.setSize(a, false, 4, 4, 0);  // hidden columns aren't offered
    auto list = [](const std::vector<int>& v) { std::string o; for (int x : v) o += std::to_string(x) + " "; return o; };
    EQ(list(pageColumns(w, a)), "1 2 3 5 6 "); EQ(list(pageColumns(w, b)), "");
    Page cal = newPage(w, PageKind::Calendar, a), cards = newPage(w, PageKind::Cards, a), over = newPage(w, PageKind::Overview, a), det = newPage(w, PageKind::Details, a);
    EQ(std::to_string(cal.dateCol) + std::to_string(cal.colorCol), "21"); EQ(std::to_string(cards.items.size()) + std::to_string(det.items.size()) + std::to_string(over.items.size()) + std::to_string(over.sheet), "4500");
    // Rows, sorted and searched
    EQ(list(pageRows(w, cards)), "0 1 2 3 "); EQ(list(pageRows(w, cards, " PAINT")), "0 2 "); EQ(list(pageRows(w, cards, "nothing")), "");
    cards.sortCol = 4; EQ(list(pageRows(w, cards)), "3 0 1 2 "); cards.descending = true; EQ(list(pageRows(w, cards)), "1 0 3 2 "); cards.sortCol = 1; cards.descending = false; EQ(list(pageRows(w, cards)), "0 2 1 3 ");
    cards.filter.conditions = {{1, Match::Is, "Open"}}; EQ(list(pageRows(w, cards)), "0 2 "); EQ(rowName(w, a, 1), "Sand");
    // Days
    auto days = [&] { std::string o; for (auto& e : dayEntries(w, cal, pageRows(w, cal))) o += std::to_string(e.row) + ":" + std::to_string(e.to - e.from) + (e.time > 0 ? "t" : "") + " "; return o; };
    EQ(days(), "0:0 1:0t 3:0 "); cal.endCol = 3; EQ(days(), "0:3 1:0t 3:0 ");
    OK(canMove(w, cal, 0) && !canMove(w, cal, 2)); moveDays(w, cal, 0, 5); EQ(w.display(a, 0, 3), "2/7/2027"); w.undo(); EQ(w.display(a, 0, 3), "2/2/2027"); moveDays(w, cal, 1, -4); EQ(w.display(a, 1, 2), "1/1/2027 9:30"); w.undo();
    cal.edits = false; OK(!canMove(w, cal, 0)); cal.edits = true;
    w.setInput(a, 3, 2, "=DATE(2027,1,5)"); OK(!canMove(w, cal, 3)); moveDays(w, cal, 3, 1); EQ(w.inputText(a, 3, 2), "=DATE(2027, 1, 5)");
    // Typing in a field
    OK(!canEdit(w, a, 0, 5)); setField(w, a, 0, 5, {"9", ""}); EQ(w.inputText(a, 0, 5), "=E1*2"); setField(w, a, 0, 0, {"=1+1", ""}); EQ(w.display(a, 0, 0), "=1+1"); EQ(w.inputText(a, 0, 0), "'=1+1"); setField(w, a, 0, 0, {w.inputText(a, 0, 0), ""}); EQ(w.display(a, 0, 0), "=1+1");
    setField(w, a, 0, 6, {"Big", "<p><b>Big</b></p>"}); OK(w.sheet(a)->at(0, 6).rich != nullptr); setField(w, a, 0, 6, {"", ""}); OK(w.valueAt(a, 0, 6).isBlank());
    // Kept in the workbook, with undo
    cal.id = 1; cal.name = "Plan"; cal.about = "<p>A \"plan\"</p>"; cal.span = Span::Week; cal.details = 4; cards.id = 2; cards.name = "Cards"; cards.details = 1; cards.filter.all = false; cards.filter.sets = {{true, {{0, Match::Contains, "a\nb"}}}};
    over.id = 3; over.cover = std::make_shared<const std::string>("pretend\0picture", 15); over.items = {{PageItem::Group, 0, 0, "Pages", "", "", true}, {PageItem::PageLink, 0, 1, "", "See", "", false}, {PageItem::PageLink, 0, 99, "", "", "", false}, {PageItem::WebLink, 0, 0, "Site", "", "example.com", false}, {PageItem::Field, 1, 0, "", "", "", false}};
    det.id = 4; det.underCol = 1; det.items.push_back({PageItem::Section, 0, 0, "More", "", "", false});
    det.items.back().color = 0x2D7FF9; over.items[0].color = 0xFFFFFF; over.items[1].color = 5;  // a link has no color of its own
    w.setInterfaces({{1, "Home", {over, cal}}, {2, "", {cards, det}}});
    const Interfaces all = w.interfaces();
    EQ(std::to_string(all[1].pages[1].items.back().color), "2981881"); EQ(std::to_string(all[0].pages[0].items[0].color) + std::to_string(all[0].pages[0].items[1].color), "16777215-1");
    EQ(all[1].name, "Interface"); EQ(std::to_string(all[0].pages[0].items.size()), "3"); EQ(std::to_string(all[1].pages[0].details) + std::to_string(all[0].pages[1].details), "04"); EQ(std::to_string(freePageId(all)), "5");
    EQ(std::to_string(w.undo()), "0"); OK(w.interfaces().empty()); w.redo(); OK(w.interfaces() == all);
    auto same = [&] { Workbook v; const std::string c = p + "2"; fs::remove(c); OK(w.saveCopy(c, &err)); OK(v.open(c, &err)); return v.interfaces() == w.interfaces(); };
    OK(same());
    // Columns that move, options with new names, pages that go
    w.insertLines(a, false, 1, 1); { const Page& c = w.interfaces()[0].pages[1]; EQ(std::to_string(c.dateCol) + std::to_string(c.endCol) + std::to_string(c.colorCol), "342"); EQ(std::to_string(w.interfaces()[1].pages[0].filter.conditions[0].col), "2"); } OK(same()); w.undo(); OK(w.interfaces() == all);
    w.deleteLines(a, false, 2, 1); EQ(std::to_string(w.interfaces()[0].pages[1].dateCol), "-1"); EQ(std::to_string(w.interfaces()[1].pages[1].items.size()), "5"); OK(same()); w.undo(); OK(same());
    t = w.sheet(a)->colType.at(1); t.options[0].name = "To do"; w.setColumnType(a, 1, t, {{"Open", "To do"}}); EQ(w.interfaces()[1].pages[0].filter.conditions[0].value, "To do");
    { Interfaces x = w.interfaces(); std::swap(x[0], x[1]); std::swap(x[0].pages[0], x[0].pages[1]); x[1].pages.pop_back(); w.setInterfaces(x); } EQ(std::to_string(w.interfaces()[1].pages[0].items.size()), "2"); OK(same()); OK(w.flush(&err)); EQ(err, "");
    // Lines, conditions and labels of fields
    {
        auto at = [&]() -> const Page& { return *findPage(w.interfaces(), 4); };
        auto lines = [&](const Page& p) { std::string o; for (auto& x : p.items) o += (x.isSection() ? "|" : x.beside ? "+" : " ") + (x.isSection() ? "" : std::to_string(x.col)); return o; };
        auto put = [&](std::function<void(Page&)> fn) { Interfaces x = w.interfaces(); fn(const_cast<Page&>(*findPage(x, 4))); w.setInterfaces(x); };
        put([](Page& p) { p.items = {}; for (int c : {1, 2, 3, 6}) { PageItem i; i.col = c; p.items.push_back(i); } p.items[1].beside = true; p.items[1].size = 2; p.items[1].locked = true; p.items[1].title = "When"; PageItem n; n.type = PageItem::Section; n.title = "More"; n.side = true; n.beside = true; n.when.conditions = {{1, Match::Is, "To do"}}; p.items.insert(p.items.begin() + 2, n); p.items[3].beside = true; p.items[4].when.all = false; p.items[4].when.conditions = {{4, Match::Greater, "2"}, {5, Match::Empty, ""}}; p.items[4].when.sets = {{true, {{0, Match::Contains, "a"}}}}; });
        EQ(lines(at()), " 1+2| 3 6"); OK(same());
        auto shown = [&](int r) { std::string o; for (char c : shownFields(w, a, r, at().items)) o += c ? '1' : '0'; return o; };
        for (int r = 0; r < 4; ++r) { const bool on = w.display(a, r, 1) == "To do"; EQ(shown(r).substr(0, 4), on ? "1111" : "1100"); if (!on) EQ(shown(r), "11000"); }
        // An option gets a new name, and columns move or go
        ColumnType n = w.sheet(a)->colType.at(1); n.options[0].name = "Waiting"; w.setColumnType(a, 1, n, {{"To do", "Waiting"}}); EQ(at().items[2].when.conditions[0].value, "Waiting"); w.undo();
        w.insertLines(a, false, 0, 1); EQ(lines(at()), " 2+3| 4 7"); EQ(std::to_string(at().items[2].when.conditions[0].col), "2"); w.undo();
        w.deleteLines(a, false, 1, 1); EQ(lines(at()), " 1| 2 5"); OK(!at().items[1].when.filters()); w.undo(); EQ(lines(at()), " 1+2| 3 6"); OK(same());
        put([&](Page& p) { moveItem(p.items, 4, 1, true); }); EQ(lines(at()), " 1+6+2| 3"); w.undo();
        // By whole lines: " 1+2| 3 6"
        { std::string o; for (int i = 0; i < 5; ++i) for (bool d : {false, true}) o += std::to_string(nextPlace(at().items, i, d)) + " "; EQ(o, "0 2 0 3 0 4 2 5 3 5 "); }
        put([&](Page& p) { pairFields(w, p, 2); }); EQ(lines(at()), " 1+2| 3 6");
        // Files from before there were lines
        const std::string c = p + "3"; fs::remove(c); OK(w.saveCopy(c, &err));
        sqlite3* db = nullptr; sqlite3_open(c.c_str(), &db);
        EQ(std::to_string(sqlite3_exec(db, "UPDATE interface_page SET json=replace(json, '\"lines\":true', '\"columns\":3') WHERE id=4; UPDATE interface_item SET json=replace(json, ',\"beside\":true', '') WHERE page_id=4", nullptr, nullptr, nullptr)), "0"); sqlite3_close(db);
        Workbook v; OK(v.open(c, &err)); EQ(lines(*findPage(v.interfaces(), 4)), " 1+2| 3 6");
    }
    // The sheet can go; the pages stay, with nothing to show
    w.removeSheet(a); OK(pageRows(w, cards).empty() && pageColumns(w, a).empty() && dayEntries(w, cal, {0}).empty()); OK(same()); w.undo(); EQ(std::to_string(pageRows(w, w.interfaces()[0].pages[1]).size()), "2");
}

static void charts() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cells-tests"; fs::create_directories(dir);
    const std::string p = (dir / "charts.cells").string(); fs::remove(p);
    std::string err;
    Workbook w; OK(w.create(p, &err));
    const int a = w.order()[0], b = w.addSheet("Other");
    const char* names[] = {"Item", "Status", "Day", "Price", "Count", "Paid", "Tags"};
    for (int c = 0; c < 7; ++c) w.setColumnTitle(a, c, names[c]);
    const char* rows[][7] = {{"Saw", "Open", "1/30/2027", "10", "1", "TRUE", "red, blue"}, {"Oil", "Done", "3/2/2027", "20.5", "2", "", "red"}, {"Nail", "Open", "3/9/2027", "5", "", "TRUE", ""}, {"Glue", "", "", "-3", "4", "", "blue"}};
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 7; ++c) if (*rows[r][c]) w.setInput(a, r, c, rows[r][c]);
    ColumnType t; t.kind = Kind::Select; t.add("Done"); t.add("Open"); t.add("Never"); w.setColumnType(a, 1, t);
    t = {}; t.kind = Kind::Date; t.format = "m/d/yyyy"; w.setColumnType(a, 2, t);
    t = {}; t.kind = Kind::Currency; t.setLook({}); w.setColumnType(a, 3, t);
    t = {}; t.kind = Kind::Checkbox; w.setColumnType(a, 5, t);
    t = {}; t.kind = Kind::MultiSelect; t.add("red"); t.add("blue"); w.setColumnType(a, 6, t);
    auto text = [&](const Chart& c) {
        const ChartData d = chartData(w, c);
        if (!d.problem.empty()) return d.problem;
        std::string o = d.value;
        for (auto& l : d.labels) o += l + "|";
        for (auto& x : d.series) { o += " " + x.name + ":"; for (double y : x.y) o += (std::isnan(y) ? "-" : numberToText(y)) + ","; for (auto& q : x.points) o += numberToText(q.x) + "/" + numberToText(q.y) + ","; }
        return o;
    };
    Chart c; c.sheet = a;
    EQ(text(c), "Choose a column to group by.");
    c.by = 1; EQ(text(c), "Done|Open|Empty| Rows:1,2,1,");  // options in their own order
    c.measures = {{Calc::Sum, 3}}; EQ(text(c), "Done|Open|Empty| Sum of Price:20.5,15,-3,");
    c.order = ChartOrder::Value; EQ(text(c), "Empty|Open|Done| Sum of Price:-3,15,20.5,"); c.order = ChartOrder::LabelDown; EQ(text(c), "Empty|Open|Done| Sum of Price:-3,15,20.5,"); c.order = ChartOrder::Label;
    c.measures = {{Calc::Sum, 3}, {Calc::Average, 4}}; EQ(text(c), "Done|Open|Empty| Sum of Price:20.5,15,-3, Average Count:2,1,4,"); EQ(chartTitle(w, c), "Sum of Price and Average Count by Status");
    c.measures = {{}}; c.split = 5; EQ(text(c), "Done|Open|Empty| Not checked:1,0,1, Checked:0,2,0,");
    c.split = -1; c.by = 6; EQ(text(c), "red|blue|Empty| Rows:2,2,1,");  // a row counts for each of its options
    { const ChartData d = chartData(w, c); EQ(std::to_string(d.series[0].rows[1].size()) + std::to_string(d.series[0].rows[1][1]), "23"); }
    // The smallest go together, and averages stay right
    c.by = 0; c.most = 2; c.measures = {{Calc::Average, 3}}; EQ(text(c), "Oil|Saw|Other| Average Price:20.5,10,1,"); c.most = 12;
    // Time, with the months between
    c.by = 2; c.step = DateStep::Month; c.measures = {{Calc::Sum, 3}}; EQ(text(c), "January 2027|February 2027|March 2027| Sum of Price:10,0,25.5,"); EQ(chartTitle(w, c), "Sum of Price by month");
    { const ChartData d = chartData(w, c); OK(d.dates); EQ(d.notes.size() ? d.notes[0] : "", "1 row has no date in Day."); EQ(d.ticks[0], "Jan"); }
    c.measures = {{Calc::Average, 3}}; EQ(text(c), "January 2027|February 2027|March 2027| Average Price:10,-,12.75,");
    c.step = DateStep::Quarter; EQ(text(c), "Q1 2027| Average Price:11.8333333333333,"); c.step = DateStep::Auto; EQ(std::to_string(chartData(w, c).labels.size()), "39"); c.step = DateStep::Week; EQ(chartData(w, c).labels[0], "Week of Jan 25, 2027");
    w.setInput(a, 3, 2, "1/1/1905"); c.step = DateStep::Day; { const ChartData d = chartData(w, c); OK(d.labels.size() <= size_t(kMaxSteps)); EQ(std::to_string(d.notes.size()), "1"); } w.undo();
    // Pies leave out what isn't above zero
    c = {}; c.sheet = a; c.kind = ChartKind::Pie; c.by = 1; c.measures = {{Calc::Sum, 3}}; EQ(text(c), "Done|Open| Sum of Price:20.5,15,"); EQ(std::to_string(chartData(w, c).colors.size()) + std::to_string(chartData(w, c).notes.size()), "21");
    // Scatter
    c.kind = ChartKind::Scatter; c.by = 3; c.measures = {{Calc::Sum, 4}}; EQ(text(c), " Count:10/1,20.5/2,-3/4,"); c.split = 1; EQ(text(c), " Done:20.5/2, Open:10/1, Empty:-3/4,");
    // One number, filters, mistakes
    c = {}; c.sheet = a; c.kind = ChartKind::Number; EQ(text(c).substr(0, 1), "4"); c.measures = {{Calc::Sum, 3}}; EQ(chartData(w, c).value, "$32.50"); c.target = "$100"; OK(chartData(w, c).target == 100.0);
    c.filter.conditions = {{1, Match::Is, "Open"}}; EQ(chartData(w, c).value, "$15.00"); c.kind = ChartKind::Column; c.by = 1; c.filter.conditions[0].value = "Never"; EQ(text(c), "No rows match this filter."); c.filter = {};
    w.setInput(a, 0, 3, "=1/0"); EQ(text(c), "Done|Open|Empty| Sum of Price:20.5,-,-3,"); c.kind = ChartKind::Number; EQ(chartData(w, c).value, "#DIV/0!"); w.undo();
    // A filter doesn't change the color of what stays
    c.kind = ChartKind::Column; c.by = 1; c.split = 0; { const int was = chartData(w, c).series[2].slot; const std::string n = chartData(w, c).series[2].name; c.filter.conditions = {{0, Match::Is, n}}; const ChartData d = chartData(w, c); EQ(d.series[0].name, n); EQ(std::to_string(d.series[0].slot), std::to_string(was)); }
    for (int i = 0; i < 20; ++i) w.setInput(b, i, 0, "n" + std::to_string(i));
    { Chart e; e.sheet = b; e.by = 0; e.split = 0; const ChartData d = chartData(w, e); EQ(std::to_string(d.series.size()) + d.series[7].name, "8Other"); std::set<int> slots; for (auto& x : d.series) slots.insert(x.slot); EQ(std::to_string(slots.size()), "8"); EQ(std::to_string(d.labels.size()), "13"); }
    // Axes
    auto ticks = [](double lo, double hi, int n, const std::string& f, bool whole = false) { std::string o; const auto l = axisTicks(lo, hi, n, whole); for (double v : l) o += axisText(v, f, l[1] - l[0], std::max(std::abs(l.front()), std::abs(l.back()))) + " "; return o; };
    EQ(ticks(0, 97, 5, ""), "0 20 40 60 80 100 "); EQ(ticks(0, 43000, 5, "\"$\"#,##0.00"), "$0 $10K $20K $30K $40K $50K "); EQ(ticks(-3, 21, 5, ""), "-5 0 5 10 15 20 25 "); EQ(ticks(0, 0.9, 5, "0%"), "0% 20% 40% 60% 80% 100% "); EQ(ticks(0, 0, 4, ""), "0 0.5 1.0 "); EQ(ticks(0, 2, 5, "", true), "0 1 2 "); EQ(ticks(0, 1.2e7, 4, ""), "0 5M 10M 15M ");
    // A new dashboard, kept in the workbook
    Page d = newPage(w, PageKind::Dashboard, a); for (auto& c : starterCharts(w, a)) { PageItem i; i.type = PageItem::Plot; i.chart = c; d.items.push_back(i); } d.id = 1; d.name = "Board";
    { std::string o; for (auto& i : d.items) o += std::string(chartKindName(i.chart.kind)) + std::to_string(i.chart.wide) + " "; EQ(o, "number3 number3 number3 number3 line8 donut4 column6 bar6 "); }
    d.items[4].chart.filter.all = false; d.items[4].chart.filter.conditions = {{1, Match::Is, "Open"}}; d.items[4].chart.filter.sets = {{true, {{0, Match::Contains, "x"}}}}; d.items[5].chart.split = 1; d.items[5].chart.target = "5"; d.items[6].chart.measures = {{Calc::Sum, 3}, {}}; d.items[7].title = "My \"bars\"";
    PageItem words; words.type = PageItem::Words; words.title = "Money"; d.items.insert(d.items.begin() + 4, words);
    w.setInterfaces({{1, "Home", {d}}});
    const Interfaces all = w.interfaces(); EQ(std::to_string(all[0].pages[0].items.size()), "9");
    auto same = [&] { Workbook v; const std::string c = p + "2"; fs::remove(c); OK(w.saveCopy(c, &err)); OK(v.open(c, &err)); return v.interfaces() == w.interfaces(); };
    OK(same());
    auto chart = [&](int i) { return w.interfaces()[0].pages[0].items[i].chart; };
    w.insertLines(a, false, 1, 1); EQ(std::to_string(chart(5).by) + std::to_string(chart(5).filter.conditions[0].col) + measuresText(chart(7).measures), "32sum:4 none:-1"); OK(same()); w.undo(); OK(w.interfaces() == all);
    w.deleteLines(a, false, 3, 1); EQ(measuresText(chart(7).measures) + measuresText(chart(5).measures), "none:-1none:-1"); w.undo();
    t = w.sheet(a)->colType.at(1); t.options[1].name = "To do"; w.setColumnType(a, 1, t, {{"Open", "To do"}}); EQ(chart(5).filter.conditions[0].value, "To do"); w.undo();
    w.removeSheet(a); EQ(chartData(w, chart(5)).problem, "The sheet this showed was deleted. Undo brings it back."); OK(same()); w.undo();
    EQ(std::to_string(starterCharts(w, b).size()), "1"); OK(w.flush(&err)); EQ(err, "");
    // A file from 0.16 has no table for the filters of charts until the first one is saved
    { const std::string c = p + "3"; fs::remove(c); OK(w.saveCopy(c, &err)); sqlite3* db = nullptr; sqlite3_open(c.c_str(), &db); sqlite3_exec(db, "DROP TABLE interface_item_rule", nullptr, nullptr, nullptr); sqlite3_close(db);
      { Workbook v; OK(v.open(c, &err)); EQ(std::to_string(v.interfaces()[0].pages[0].items.size()), "9"); v.setInterfaces(w.interfaces()); OK(v.flush(&err)); EQ(err, ""); }
      Workbook v; OK(v.open(c, &err)); OK(v.interfaces() == w.interfaces()); }
}

// The person's own file
static void reports() {
    namespace fs = std::filesystem;
    const std::string p = (fs::temp_directory_path() / "cells_reports.cells").string();
    fs::remove(p);
    std::string err;
    Workbook w; OK(w.create(p, &err));
    const int a = w.order()[0];
    const char* names[] = {"Item", "Region", "Day", "Price", "Cost", "Qty", "Paid", "Tags"};
    for (int c = 0; c < 8; ++c) w.setColumnTitle(a, c, names[c]);
    const char* rows[][8] = {{"Saw", "West", "1/30/2026", "10", "4", "2", "TRUE", "red, blue"}, {"Oil", "East", "3/2/2026", "20", "15", "1", "", "red"}, {"Nail", "West", "3/9/2026", "5", "1", "10", "TRUE", ""}, {"Glue", "", "", "8", "9", "3", "", "blue"}, {"Saw", "East", "1/5/2027", "10", "4", "4", "", ""}};
    for (int r = 0; r < 5; ++r) for (int c = 0; c < 8; ++c) if (*rows[r][c]) w.setInput(a, r, c, rows[r][c]);
    ColumnType t; t.kind = Kind::Date; t.format = "m/d/yyyy"; w.setColumnType(a, 2, t);
    t = {}; t.kind = Kind::Currency; t.setLook({}); w.setColumnType(a, 3, t); w.setColumnType(a, 4, t);
    t = {}; t.kind = Kind::Checkbox; w.setColumnType(a, 6, t);
    t = {}; t.kind = Kind::MultiSelect; t.add("red"); t.add("blue"); w.setColumnType(a, 7, t);
    auto text = [&](const Report& r, const std::vector<ReportFilter>& more = {}) {
        const ReportData d = reportData(w, r, more);
        if (!d.problem.empty()) return d.problem;
        std::string o = std::string(markName(d.mark)) + " ";
        auto head = [&](const std::vector<ReportData::Head>& l, int i) { std::string h; for (auto& x : l[i].labels) h += (h.empty() ? "" : "/") + x; return h; };
        auto num = [](double v) { return std::isnan(v) ? std::string("-") : numberToText(v); };
        for (auto& m : d.marks) {
            o += head(d.across, m.across) + "|" + head(d.down, m.down);
            if (m.color >= 0) o += "|" + d.colors[m.color].name;
            for (double v : m.x) o += " x" + num(v);
            for (double v : m.y) o += " y" + num(v);
            if (d.shaded) o += " c" + num(m.shade);
            if (d.sized) o += " s" + num(m.size);
            for (auto& l : m.label) o += " \"" + l + "\"";
            o += ", ";
        }
        return o;
    };
    auto col = [](int c, Calc k = Calc::None) { Pill q; q.col = c; q.calc = k; q.total = k != Calc::None; return q; };
    Pill count; count.total = true;
    Report r; r.id = 1; r.sheet = a;
    EQ(text(r), "Put fields on Columns and Rows to start."); EQ(reportTitle(w, r), "New report");
    // Headings and numbers, and how the marks look by themselves
    r.across = {col(1)}; EQ(text(r), "text East|, West|, Empty|, ");
    r.down = {col(3, Calc::Sum)}; EQ(text(r), "bar East| y30, West| y15, Empty| y8, "); EQ(reportTitle(w, r), "Sum of Price by Region");
    r.across[0].order = ChartOrder::ValueDown; EQ(text(r), "bar East| y30, West| y15, Empty| y8, "); r.across[0].order = ChartOrder::Value; EQ(text(r), "bar Empty| y8, West| y15, East| y30, ");
    r.across[0].order = ChartOrder::Label; r.across[0].most = 1; EQ(text(r), "bar East| y30, "); EQ(reportData(w, r).notes[0], "Region: the largest 1 of 3."); r.across[0].most = 0;
    r.color = {col(6)}; EQ(text(r), "bar East||Not checked y30, West||Checked y15, Empty||Not checked y8, ");
    r.color = {col(4, Calc::Sum)}; EQ(text(r), "bar East| y30 c19, West| y15 c5, Empty| y8 c9, "); r.color.clear();
    r.across = {col(1), col(0)}; EQ(text(r), "bar East/Oil| y20, East/Saw| y10, West/Nail| y5, West/Saw| y10, Empty/Glue| y8, ");
    r.across = {col(7)}; r.down = {count}; EQ(text(r), "bar red| y2, blue| y2, Empty| y2, ");  // a row counts for each of its options
    r.color = {col(7)}; EQ(text(r), "bar red||red y2, blue||blue y2, Empty||Empty y2, "); r.color.clear();
    // Time follows on, also where there is nothing
    Pill day = col(2); day.step = DateStep::Month; r.across = {day}; r.down = {col(3, Calc::Sum)};
    { const ReportData d = reportData(w, r); EQ(std::to_string(d.across.size()) + d.across[1].labels[0] + std::to_string(d.marks.size()) + markName(d.mark), "13February 20263line"); OK(d.acrossFollows); EQ(d.notes[0], "1 row has no date in Month of Day."); }
    day.step = DateStep::Year; r.across = {day, col(1)}; EQ(text(r), "bar 2026/East| y20, 2026/West| y15, 2027/East| y10, ");
    // Ranges
    Pill range = col(3); range.ranges = true; r.across = {range}; r.down = {count}; { const ReportData d = reportData(w, r); EQ(d.across[0].labels[0] + ", " + d.across.back().labels[0] + " " + markName(d.mark), "$4 to $6, $20 to $22 bar"); }
    // Dots
    r.across = {col(3, Calc::Sum)}; r.down = {col(4, Calc::Sum)}; r.detail = {col(0)}; EQ(text(r), "circle | x8 y9, | x5 y1, | x20 y15, | x20 y8, ");
    r.detail = {Pill()}; EQ(std::to_string(reportData(w, r).marks.size()), "5"); EQ(reportTitle(w, r), "Sum of Cost and Sum of Price by Each row"); r.detail.clear();
    // Tables, and a number by itself
    r = {}; r.id = 1; r.sheet = a; r.label = {col(3, Calc::Sum)}; EQ(text(r), "text | \"$53.00\", "); OK(reportData(w, r).number());
    r.across = {col(1)}; r.down = {col(6)}; EQ(text(r), "text East|Not checked \"$30.00\", Empty|Not checked \"$8.00\", West|Checked \"$15.00\", "); OK(!reportData(w, r).number());
    r.mark = MarkKind::Pie; EQ(text(r).substr(0, 42), "pie East|Not checked s30 \"$30.00\", Empty|N");

    // Calculated fields, by row and as totals
    Reports all;
    auto field = [&](int id, const std::string& name, const std::string& f, const std::string& format = {}) {
        std::string why;
        CalcField x{id, a, name, storeFormula(w, a, f, &why), format};
        if (!why.empty()) return why;
        const FieldInfo i = fieldInfo(w, x);
        if (!i.error.empty()) return i.error;
        all = w.reports(); std::erase_if(all.fields, [&](auto& o) { return o.id == id; }); all.fields.push_back(x); w.setReports(all);
        return std::string(i.total ? "total " : "row ") + (i.adds ? "adds " : "") + i.sample + " " + i.format;
    };
    EQ(field(1, "Profit", "=[Price] - [cost]"), "row $6.00 \"$\"#,##0.00"); EQ(w.reports().fields[0].formula, "[#3] - [#4]"); EQ(showFormula(w, a, "[#3] - [#4]"), "[Price] - [Cost]");
    EQ(field(2, "Margin", "SUM([Profit]) / SUM([Price])", "0.0%"), "total 37.7% 0.0%"); EQ(field(3, "Takings", "SUM([Price] * [Qty])"), "total adds $154.00 \"$\"#,##0.00"); EQ(field(4, "Size", "IF([Qty] >= 4, \"Many\", \"Few\")"), "row Few ");
    EQ(field(5, "Kinds", "COUNTD([Item])"), "total 4 "); EQ(field(6, "Best", "MAX([Price], [Cost])"), "row $10.00 \"$\"#,##0.00"); EQ(field(7, "Double", "[Margin] * 2"), "total 0.75 "); EQ(field(8, "Grade", "IF([Margin] > 0.3, \"Good\", \"Poor\")"), "total Good ");
    EQ(field(9, "Mid", "AVG([Price])"), "total $10.60 \"$\"#,##0.00"); EQ(field(9, "Both", "AND([Paid], [Price] > 7)"), "row Checked ");
    EQ(field(9, "x", "[Nope] + 1"), "There's no field called Nope"); EQ(field(9, "x", "SUM([Price]) + [Cost]"), "[Cost] is outside of a total. Put it in a function such as SUM, MIN or MAX"); EQ(field(9, "x", "SUM([Margin])"), "[Margin] is a total already, so it can't be in another one");
    EQ(field(9, "x", "B2 * 2"), "Calculated fields work with columns, not cells. Write a column as [Price]"); EQ(field(9, "x", "NOPE([Price])"), "There's no function called NOPE"); EQ(field(9, "x", "SUM([Price]"), "Missing a closing bracket"); EQ(field(9, "x", "[Price] +"), "The formula ends too soon"); EQ(field(9, "x", ""), "Write a formula, such as SUM([Price]) or [Price] * 2");
    EQ(field(1, "Profit", "[Margin] + 1"), "This field goes around in a circle: it uses itself"); EQ(field(9, "x", "[Price"), "Unexpected [");
    EQ(field(9, "Quoted", "\"[Price]\" & [Item]"), "row [Price]Saw "); EQ(field(9, "Let", "LET(n, SUM([Price]), n * 2)"), "total 106 ");
    w.setScripts({{1, "f", "cells.defineFunction({name:'TAXED', params:[{name:'x', type:'number'}], run: x => x * 1.1})"}}); EQ(field(10, "Taxed", "TAXED([Price])"), "row 11 "); w.undo(); w.undo();
    auto calc = [](int f, Calc k = Calc::None, bool total = true) { Pill q; q.field = f; q.calc = k; q.total = total; return q; };
    r = {}; r.id = 1; r.sheet = a; r.across = {col(1)}; r.down = {calc(2)}; EQ(text(r), "bar East| y0.366666666666667, West| y0.666666666666667, Empty| y-0.125, "); EQ(reportTitle(w, r), "Margin by Region"); EQ(reportData(w, r).ys[0].format, "0.0%");
    r.down = {calc(1, Calc::Sum)}; EQ(text(r), "bar East| y11, West| y10, Empty| y-1, "); EQ(reportTitle(w, r), "Sum of Profit by Region"); r.down = {calc(5)}; EQ(text(r), "bar East| y2, West| y2, Empty| y1, ");
    r.across = {calc(4, Calc::None, false)}; r.down = {calc(3)}; EQ(text(r), "bar Few| y64, Many| y90, "); r.color = {calc(8)}; EQ(text(r), "bar Few||Poor y64, Many||Good y90, "); r.color.clear();
    OK(isMeasure(w, a, -1, 1)); OK(isMeasure(w, a, -1, 2)); OK(!isMeasure(w, a, -1, 4)); OK(isMeasure(w, a, 3)); OK(!isMeasure(w, a, 2)); OK(columnPill(w, a, 3) == col(3, Calc::Sum)); OK(columnPill(w, a, -1, 2) == calc(2));

    // Filters: on rows, on totals, and those set on a dashboard
    r.across = {col(1)}; r.down = {col(3, Calc::Sum)};
    ReportFilter f; f.field = col(1); f.values = {"west"}; r.filters = {f}; EQ(text(r), "bar West| y15, "); EQ(filterText(w, a, f), "Region: west"); r.filters[0].exclude = true; EQ(text(r), "bar East| y30, Empty| y8, ");
    f = {}; f.field = col(3); f.least = "$8"; f.most = "10"; r.filters = {f}; EQ(text(r), "bar East| y10, West| y10, Empty| y8, "); EQ(filterText(w, a, f), "Price: $8 to 10"); f.least = "ten"; EQ(badLimit(w, a, f), "\"ten\" isn't a number"); f.least = "12"; EQ(badLimit(w, a, f), "The first has to be smaller than the second");
    f = {}; f.field = col(2); f.least = "3/1/2026"; f.most = "12/31/2026"; r.filters = {f}; EQ(text(r), "bar East| y20, West| y5, "); EQ(badLimit(w, a, f), ""); f.least = "soon"; OK(!badLimit(w, a, f).empty());
    f = {}; f.field = day; f.values = {"2027"}; r.filters = {f}; EQ(text(r), "bar East| y10, "); { std::string o; for (auto& v : pillValues(w, a, day)) o += v + " "; EQ(o, "2026 2027 "); }
    f = {}; f.field = calc(2); f.least = "0.5"; r.filters = {f}; EQ(text(r), "bar West| y15, "); f.field = calc(4, Calc::None, false); f.least = ""; f.values = {"Many"}; r.filters = {f}; EQ(text(r), "bar East| y10, West| y5, ");
    f.values = {"Few"}; EQ(text(r, {f}), "bar East| y20, West| y10, Empty| y8, "); f.values = {"None"}; EQ(text(r, {f}), "No rows match the filters."); r.filters.clear();

    // Ready-made visuals
    r = {}; r.id = 1; r.sheet = a; OK(!canShow(w, r, Visual::Bars)); addPill(w, r, columnPill(w, a, 3)); addPill(w, r, col(1)); EQ(text(r), "bar East| y30, West| y15, Empty| y8, "); addPill(w, r, col(6)); EQ(std::to_string(r.color[0].col), "6");
    { std::string o; for (int i = 0; i < kVisuals; ++i) o += canShow(w, r, Visual(i)) ? "y" : "n"; EQ(o, "yyyyyynnynyyy"); }
    for (int i = 0; i < kVisuals; ++i) if (canShow(w, r, Visual(i))) { Report q = r; showAs(w, q, Visual(i)); const ReportData d = reportData(w, q); EQ(d.problem, ""); OK(!d.marks.empty()); }
    { Report q = r; showAs(w, q, Visual::Pie); EQ(text(q), "pie East||Not checked s30, West||Checked s15, Empty||Not checked s8, "); showAs(w, q, Visual::Table); EQ(text(q).substr(0, 5), "text "); showAs(w, q, Visual::Tree); EQ(text(q).substr(0, 26), "square | c30 s30 \"East\" \"$"); showAs(w, q, Visual::Bars); EQ(std::to_string(q.across[0].col) + std::to_string(q.down.size()), "32"); }
    { Report q; q.sheet = a; addPill(w, q, columnPill(w, a, 3)); addPill(w, q, columnPill(w, a, 4)); EQ(markName(reportData(w, q).mark), "circle"); OK(canShow(w, q, Visual::Scatter)); showAs(w, q, Visual::Scatter); EQ(std::to_string(reportData(w, q).marks.size()), "5"); }

    // Kept in the workbook: saved, undone, and following their columns
    f = {}; f.field = col(7); f.values = {"red", "two\nlines"}; f.exclude = f.shown = true; f.values.pop_back(); r.filters = {f}; f = {}; f.field = col(3); f.least = "1"; r.filters.push_back(f);
    r.name = "By \"region\""; r.about = "All of it"; r.tone = 3; r.target = "20"; r.stack = Stack::Share; r.numbers = false; r.tip = {calc(2)}; r.across[0].order = ChartOrder::ValueDown; r.across[0].most = 5;
    all = w.reports(); Report other; other.id = 2; other.sheet = a; other.down = {calc(3)}; all.sheets = {r, other}; w.setReports(all); all = w.reports(); OK(all.sheets[0] == r);
    Page board; board.id = 1; board.kind = PageKind::Dashboard; board.sheet = a; { PageItem i; i.type = PageItem::Show; i.report = 1; i.wide = 8; i.tall = 2; i.title = "Mine"; board.items = {i}; i.report = 2; board.items.push_back(i); i.report = 9; board.items.push_back(i); }
    w.setInterfaces({{1, "Home", {board}}}); EQ(std::to_string(w.interfaces()[0].pages[0].items.size()), "2");
    auto same = [&] { Workbook v; const std::string c = p + "2"; fs::remove(c); OK(w.saveCopy(c, &err)); OK(v.open(c, &err)); return v.interfaces() == w.interfaces() && v.reports() == w.reports(); };
    OK(same());
    w.insertLines(a, false, 1, 1); EQ(std::to_string(w.reports().sheets[0].across[0].col) + w.reports().fields[0].formula, "2[#4] - [#5]"); EQ(text(w.reports().sheets[1]), "bar | y154, "); OK(same()); w.undo(); OK(w.reports() == all);
    w.moveColumns(a, 3, 1, 0); EQ(text(w.reports().sheets[1]), "bar | y154, "); w.undo();
    w.deleteLines(a, false, 4, 1); EQ(showFormula(w, a, w.reports().fields[0].formula), "[Price] - [?]"); EQ(reportData(w, w.reports().sheets[0]).problem, "Margin: A field that this used was deleted."); { Report q = w.reports().sheets[1]; q.down = {calc(1, Calc::Sum)}; EQ(text(q), "Profit: A field that this used was deleted."); } w.undo();
    t = w.sheet(a)->colType.at(7); t.options[0].name = "Crimson"; w.setColumnType(a, 7, t, {{"red", "Crimson"}}); EQ(w.reports().sheets[0].filters[0].values[0], "Crimson"); w.undo();
    { Reports q = all; std::erase_if(q.fields, [](auto& x) { return x.id == 3; }); q.sheets.erase(q.sheets.begin()); w.setReports(q); EQ(std::to_string(w.reports().sheets[0].down.size()) + std::to_string(w.interfaces()[0].pages[0].items.size()), "01"); w.undo(); EQ(std::to_string(w.interfaces()[0].pages[0].items.size()), "2"); }
    { const int b = w.addSheet("Other"); w.removeSheet(a); EQ(reportData(w, r).problem, "The sheet this showed was deleted. Undo brings it back."); OK(same()); w.undo(); OK(b); }
    { const std::string c = p + "3"; fs::remove(c); OK(w.saveCopy(c, &err)); sqlite3* db = nullptr; sqlite3_open(c.c_str(), &db); sqlite3_exec(db, "DROP TABLE report_pill; DROP TABLE report; DROP TABLE report_field", nullptr, nullptr, nullptr); sqlite3_close(db);
      Workbook v; OK(v.open(c, &err)); OK(v.reports() == Reports()); v.setReports(all); OK(v.flush(&err)); EQ(err, ""); }

    // Filters of a whole dashboard, for report sheets of different data
    {
        const int b = w.addSheet("Bills"); const char* heads[] = {"Payee", "Due", "Total", "REGION"}; for (int c = 0; c < 4; ++c) w.setColumnTitle(b, c, heads[c]);
        const char* bills[][4] = {{"Rent", "1/31/2026", "100", "west"}, {"Water", "3/5/2026", "30", "East"}, {"Power", "4/1/2026", "50", "North"}};
        for (int r = 0; r < 3; ++r) for (int c = 0; c < 4; ++c) w.setInput(b, r, c, bills[r][c]);
        ColumnType dt; dt.kind = Kind::Date; dt.format = "d mmm yyyy"; w.setColumnType(b, 1, dt); w.setColumnType(b, 4, dt); w.setColumnTitle(b, 4, "Entered");
        const Reports kept = w.reports(); const Interfaces faces = w.interfaces();
        Reports l = kept; l.sheets.clear();
        Report x; x.id = 1; x.sheet = a; x.across = {col(1)}; x.down = {col(3, Calc::Sum)}; ReportFilter own; own.field = col(2); own.least = "1/1/2027"; own.shown = true; x.filters = {own};
        Report y; y.id = 2; y.sheet = b; y.across = {col(0)}; y.down = {col(2, Calc::Sum)}; y.detail = {col(1)};
        Report z = y; z.id = 3; z.detail.clear(); l.sheets = {x, y, z}; w.setReports(l); x = w.reports().sheets[0]; y = w.reports().sheets[1]; z = w.reports().sheets[2];
        BoardFilter f2; f2.id = 1; f2.uses = matchingFields(w, {1, 2, 3}, {a, 2, 0}); f2.skips = {3}; f2.least = "3/1/2026"; f2.most = "3/31/2026";
        EQ(std::to_string(f2.uses.size()) + " " + std::to_string(f2.uses[1].sheet == b) + std::to_string(f2.uses[1].col), "2 11");  // Due is in use there, Entered isn't
        EQ(boardFilterName(w, f2), "Day"); EQ(filterText("Dates", f2.filter(f2.uses[0])), "Dates: 3/1/2026 to 3/31/2026"); { ReportFilter q; q.least = q.most = "this month"; EQ(filterText("Dates", q), "Dates: this month"); }
        EQ(text(x), "bar East| y10, "); EQ(text(onBoard(w, x, {f2})), "bar East| y20, West| y5, ");  // instead of its own one
        EQ(text(onBoard(w, y, {f2})).substr(0, 14), "bar Water| y30"); OK(onBoard(w, z, {f2}) == z);
        { BoardFilter q = f2; q.least = q.most = ""; EQ(text(onBoard(w, x, {q})), "bar East| y30, West| y15, Empty| y8, "); Report fixed = x; fixed.filters[0].shown = false; EQ(text(onBoard(w, fixed, {q})), "bar East| y10, "); EQ(text(onBoard(w, fixed, {f2})), "No rows match the filters."); }
        BoardFilter f3; f3.id = 2; f3.name = "Where"; f3.uses = matchingFields(w, {1, 2, 3}, {b, 3, 0}); f3.values = {"West"}; EQ(std::to_string(f3.uses.size()) + std::to_string(f3.uses[1].col), "21");
        { std::string o; for (auto& v : boardFilterValues(w, f3)) o += v + " "; EQ(o, "East North west Empty "); } EQ(text(onBoard(w, z, {f3})), "bar Rent| y100, "); EQ(text(onBoard(w, y, {f2, f3})), "No rows match the filters.");
        { BoardFilter q = f3; q.exclude = true; EQ(text(onBoard(w, z, {q})), "bar Power| y50, Water| y30, "); }
        OK(!usable(w, {a, -1, 3}) && usable(w, {a, -1, 4}) && !usable(w, {b, -1, 4}) && !usable(w, {99, 1, 0}));
        // Kept with the page, and following columns, options and fields
        f3.values = {"West", "two words", ""}; f3.exclude = true; BoardFilter f4; f4.id = 3; f4.uses = {{a, -1, 4}}; BoardFilter f5; f5.id = 4; f5.uses = {{a, 7, 0}}; f5.values = {"red"};
        Page board2; board2.id = 7; board2.kind = PageKind::Dashboard; board2.sheet = a; for (int n : {1, 2, 3}) { PageItem i; i.type = PageItem::Show; i.report = n; board2.items.push_back(i); }
        board2.filters = {f2, f3, f4, f5}; w.setInterfaces({{1, "Home", {board2}}}); auto now = [&]() -> const std::vector<BoardFilter>& { return w.interfaces()[0].pages[0].filters; }; OK(now() == board2.filters); OK(same());
        w.insertLines(a, false, 1, 1); EQ(std::to_string(now()[0].uses[0].col) + std::to_string(now()[0].uses[1].col), "31"); OK(same()); w.undo(); OK(now() == board2.filters);
        w.deleteLines(a, false, 2, 1); EQ(std::to_string(now()[0].uses.size()) + std::to_string(now().size()), "14"); w.undo(); w.deleteLines(a, false, 7, 1); EQ(std::to_string(now().size()), "3"); w.undo();
        t = w.sheet(a)->colType.at(7); t.options[0].name = "Crimson"; w.setColumnType(a, 7, t, {{"red", "Crimson"}}); EQ(now()[3].values[0], "Crimson"); w.undo();
        { Reports q = w.reports(); std::erase_if(q.fields, [](auto& f) { return f.id == 4; }); std::erase_if(q.sheets, [](auto& r) { return r.id == 3; }); w.setReports(q); EQ(std::to_string(now().size()) + std::to_string(now()[0].skips.size()), "30"); w.undo(); OK(now() == board2.filters); }
        w.removeSheet(b); EQ(text(onBoard(w, x, now())), "bar East| y20, "); OK(same()); w.undo();
        w.setReports(kept); w.setInterfaces(faces); w.removeSheet(b);
    }

    // What charts showed, they show as reports
    const auto starters = starterReports(w, a); { std::string o; for (auto& [x, size] : starters) { const ReportData d = reportData(w, x); EQ(d.problem, ""); o += std::string(markName(d.mark)) + std::to_string(size.first) + " "; } EQ(o, "text3 text3 text3 text3 line8 pie4 bar6 bar6 "); }
    { Chart c; c.sheet = a; c.by = 1; c.measures = {{Calc::Sum, 3}}; c.filter.conditions = {{6, Match::Is, "Checked"}}; EQ(text(*reportFrom(w, c, {}, {})), "bar West| y15, "); c.filter.conditions = {{0, Match::Contains, "a"}}; OK(!reportFrom(w, c, {}, {})); }
    // Mistakes in cells
    w.setInput(a, 0, 3, "=1/0"); r = {}; r.sheet = a; r.across = {col(1)}; r.down = {calc(1, Calc::Sum)}; { const ReportData d = reportData(w, r); EQ(d.notes[0], "Mistakes in Profit leave holes here."); } w.undo();
    OK(w.flush(&err)); EQ(err, "");
}

static void reportSpeed() {
    Workbook w; const int a = w.addSheet("Big");
    w.begin();
    for (int r = 0; r < 100000; ++r) { Cell c; c.value = Value::text("n" + std::to_string(r % 40)); w.setCell(a, r, 0, c); c.value = Value::text("g" + std::to_string(r % 7)); w.setCell(a, r, 1, c); c.value = Value::number(r % 1000); w.setCell(a, r, 2, c); }
    w.commit();
    Reports all; all.fields = {{1, a, "P", "IF([#2] > 10, [#2] * 2, 0)", ""}, {2, a, "T", "SUM([@1]) / COUNT([#2])", ""}}; w.setReports(all);
    Report r; r.sheet = a; Pill x; x.col = 0; r.across = {x}; x.col = 1; r.color = {x}; x = {}; x.field = 2; x.total = true; r.down = {x};
    for (int k = 0; k < 2; ++k) { const auto t = std::chrono::steady_clock::now(); const size_t n = reportData(w, r).marks.size(); std::cout << n << " marks of 100,000 rows: " << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t).count() << " ms\n"; r.detail = {Pill()}; }
}

static void profiles() {
    namespace fs = std::filesystem;
    const std::string dir = (fs::temp_directory_path() / "cells_profile_test").string(), p = dir + "/profile.db";
    fs::remove_all(dir); fs::create_directories(dir);
    Profile who; Settings s; std::string err;
    OK(readProfile(p, who, s, &err)); OK(who.empty() && s.empty() && !fs::exists(p));
    OK(saveProfile(p, nullptr, {{"view.zoom", "125"}, {"view.theme", "2"}}, &err)); EQ(err, "");
#ifndef _WIN32  // there, the folder's permissions decide
    OK((fs::status(p).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
#endif
    Profile me; me.name = "Zo\xC3\xAB O'Hara"; me.email = "zoe@example.com"; me.avatar = std::make_shared<const std::string>(std::string("\x89PNG\0\1", 6));
    OK(saveProfile(p, &me, {}, &err)); OK(saveProfile(p, nullptr, {{"view.zoom", "90"}}, &err));
    OK(readProfile(p, who, s, &err)); EQ(who.name, me.name); EQ(who.email, me.email); OK(who.avatar && *who.avatar == *me.avatar); EQ(s["view.zoom"] + " " + s["view.theme"], "90 2");
    me.avatar.reset(); OK(saveProfile(p, &me, {}, &err)); OK(readProfile(p, who, s, &err)); OK(!who.avatar); EQ(std::to_string(s.size()), "2");
    { Workbook w; w.addSheet("A"); OK(!w.open(p, &err)); EQ(err, "This isn't a Cells workbook."); }
    // Files that are something else are left alone
    const std::string other = dir + "/other.db", text = dir + "/text.db";
    { sqlite3* db = nullptr; sqlite3_open(other.c_str(), &db); sqlite3_exec(db, "CREATE TABLE x (a)", nullptr, nullptr, nullptr); sqlite3_close(db); }
    if (FILE* f = std::fopen(text.c_str(), "w")) { for (int i = 0; i < 200; ++i) std::fputs("not a database ", f); std::fclose(f); }
    for (auto& f : {other, text}) {
        const auto size = fs::file_size(f);
        OK(!readProfile(f, who, s, &err)); EQ(err, "The file profile.db in that folder isn't a Cells profile."); err.clear();
        OK(!saveProfile(f, &me, {}, &err)); EQ(err, "The file profile.db in that folder isn't a Cells profile."); OK(fs::file_size(f) == size);
    }
    OK(!saveProfile(dir + "/none/profile.db", &me, {}, &err));
    fs::remove_all(dir);
}

static int64_t now = 0;
static void rowColumns(const std::string& data) {
    namespace fs = std::filesystem; const auto dir = fs::temp_directory_path() / "cells-tests"; fs::create_directories(dir);
    const int64_t day = 86400, start = 1798800000;  // in January 2027
    now = start; Workbook::clock = [] { return now; }; Workbook::person = "Ann"; Workbook::rowColumnsByDefault = true;
    auto as = [&](const char* who, int64_t at) { Workbook::person = who; now = start + at * day; };
    auto stamps = [&](const Workbook& w, int id, int r) {  // who and on which day, as the columns say it
        std::string o;
        for (auto& [c, t] : w.sheet(id)->colType) if (t.filled()) { const Value& v = w.valueAt(id, r, c); o += v.isBlank() ? "-" : v.isNumber() ? std::to_string(int64_t(std::round(v.num() - serialOf(start)))) : std::string(v.str()); o += " "; }
        return o;
    };
    auto titles = [](const Workbook& w, int id) { std::string o; for (auto& [c, t] : w.sheet(id)->colTitle) o += colName(c) + "=" + t + ";"; return o; };
    const std::string four = "=Created;F=Created By;G=Last Modified;H=Modified By;";
    T t; Workbook& w = t.wb; const int a = t.a, b = t.b;
    // Every sheet has them, and every row is filled in
    EQ(titles(w, a), "E" + four); EQ(titles(w, b), "E" + four); OK(!anyColumns(w, a)); EQ(std::to_string(w.rowColumnsAt(a)), "4");
    OK(isDateFormat(w.formatAt(*w.sheet(a), 0, 4)));
    t.set("A1", "Pen"); EQ(stamps(w, a, 0), "0 Ann 0 Ann "); EQ(stamps(w, a, 1), "- - - - ");
    EQ(t.get("E1"), formatValue(Value::number(serialOf(start)), "m/d/yyyy h:mm AM/PM"));
    as("Bo", 1); t.set("B1", "5"); EQ(stamps(w, a, 0), "0 Ann 1 Bo ");
    w.undo(); EQ(stamps(w, a, 0), "0 Ann 0 Ann "); w.redo(); EQ(stamps(w, a, 0), "0 Ann 1 Bo ");
    as("Cy", 2); t.set("B1", "5"); EQ(stamps(w, a, 0), "0 Ann 1 Bo ");  // the same again isn't a change
    w.restyle(a, {0, 0, 0, 1}, [](Style& s) { s.bold = true; }); EQ(stamps(w, a, 0), "0 Ann 1 Bo ");  // nor is a look
    // A formula's row changes when the formula does, not with its answer
    t.set("C2", "=B1*2"); EQ(stamps(w, a, 1), "2 Cy 2 Cy "); as("Di", 3); t.set("B1", "6"); EQ(t.get("C2") + " " + stamps(w, a, 1), "12 2 Cy 2 Cy "); EQ(stamps(w, a, 0), "0 Ann 3 Di ");
    // Nobody types in them
    OK(w.setInput(a, 0, 5, "Me").has_value()); OK(w.setInput(a, 0, 7, "Me").has_value()); OK(!w.setInput(a, 0, 5, "")); EQ(stamps(w, a, 0), "0 Ann 3 Di ");
    w.clear(a, {0, 4, 5, 7}); EQ(stamps(w, a, 0), "0 Ann 3 Di ");
    // Emptied, a row starts over
    w.clear(a, {1, 0, 1, 7}); EQ(stamps(w, a, 1), "- - - - "); OK(w.sheet(a)->logAt(1).empty()); w.undo(); EQ(stamps(w, a, 1), "2 Cy 2 Cy ");
    // They make room for a fifth column, for anything after them, and for a title there
    t.set("E1", "x"); EQ(titles(w, a), "F=Created;G=Created By;H=Last Modified;I=Modified By;"); EQ(t.get("E1"), "x"); EQ(stamps(w, a, 0), "0 Ann 3 Di "); w.undo(); EQ(titles(w, a), "E" + four);
    t.set("J3", "x"); EQ(t.get("J3"), "x"); EQ(std::to_string(w.rowColumnsAt(a)), "10"); w.undo(); EQ(std::to_string(w.rowColumnsAt(a)), "4");
    w.begin(); { const int c = w.openColumn(a, 8); w.setColumnTitle(a, c, "Size"); } w.commit(); EQ(titles(w, a), "E=Size;F=Created;G=Created By;H=Last Modified;I=Modified By;"); EQ(stamps(w, a, 0), "0 Ann 3 Di "); w.undo();
    OK(w.setInput(a, 0, 4, "=1+").has_value()); EQ(titles(w, a), "E" + four);
    // Answers of one formula in many cells push them along too, as one step
    t.set("A5", "=SEQUENCE(2,6)"); EQ(t.get("F6"), "12"); EQ(std::to_string(w.rowColumnsAt(a)), "6"); EQ(stamps(w, a, 4), "3 Di 3 Di "); EQ(stamps(w, a, 5), "- - - - "); w.undo(); EQ(titles(w, a), "E" + four); EQ(t.in("A5"), "");
    // Rows take their history along
    as("Ed", 4); w.insertLines(a, true, 0, 2); EQ(stamps(w, a, 0) + stamps(w, a, 2) + stamps(w, a, 3), "- - - - 0 Ann 3 Di 2 Cy 2 Cy "); w.deleteLines(a, true, 0, 1); EQ(stamps(w, a, 1), "0 Ann 3 Di "); w.undo(); w.undo(); EQ(stamps(w, a, 0), "0 Ann 3 Di ");
    w.insertLines(a, false, 0, 1); EQ(stamps(w, a, 0), "0 Ann 3 Di "); w.undo();
    t.set("A2", "Cup"); w.sortRange(a, {0, 0, 1, 7}, 0, true); EQ(t.get("A1") + " " + stamps(w, a, 0) + stamps(w, a, 1), "Cup 2 Cy 4 Ed 0 Ann 3 Di "); w.undo();
    w.sortRange(a, {0, 0, 1, 2}, 0, true); EQ(stamps(w, a, 0) + stamps(w, a, 1), "2 Cy 4 Ed 0 Ann 3 Di "); w.undo();
    w.moveCells(a, {0, 0, 0, kMaxCols - 1}, a, 9, 0); EQ(stamps(w, a, 0) + stamps(w, a, 9), "- - - - 0 Ann 3 Di "); EQ(stamps(w, a, 1), "2 Cy 4 Ed "); w.undo();
    w.copyCells(a, {0, 0, 0, 7}, a, 9, 0); EQ(t.get("A10") + " " + stamps(w, a, 9), "Pen 4 Ed 4 Ed "); EQ(titles(w, a), "E" + four); w.undo();
    w.fill(a, {0, 0, 0, 7}, {0, 0, 3, 7}); EQ(stamps(w, a, 0) + stamps(w, a, 3), "0 Ann 3 Di 4 Ed 4 Ed "); w.undo();
    w.fill(a, {0, 1, 0, 1}, {0, 1, 0, 5}); EQ(t.get("F1"), "6"); EQ(std::to_string(w.rowColumnsAt(a)), "6"); w.undo();
    { const int d = w.duplicateSheet(a); EQ(stamps(w, d, 0), "0 Ann 3 Di "); w.undo(); }
    // Types, filters, groups, sorting, formulas, forms, pages
    as("Flo", 5); { ColumnType k; k.kind = Kind::Text; w.setColumnType(a, 0, k); } EQ(stamps(w, a, 0), "0 Ann 3 Di "); w.undo();
    OK(columnKind(w, a, 4) == ColumnKind::Date && columnKind(w, a, 5) == ColumnKind::Text);
    { View v; v.conditions = {{7, Match::Is, "Di"}}; w.setView(a, v); std::set<std::string> closed; EQ(std::to_string(arrange(w, a, {}, closed).matching), "1"); w.setView(a, {}); }
    t.set("A1", "=COUNTIF(Budget!F1:F9,\"Ann\")", b); EQ(t.get("A1", b), "1"); EQ(stamps(w, b, 0), "5 Flo 5 Flo ");
    { const Form f = defaultForm(w, a); for (auto& q : f.items) OK(!w.sheet(a)->filledCol(q.col)); OK(!canEdit(w, a, 0, 5)); OK(canEdit(w, a, 0, 1)); }
    EQ(std::to_string(nextRow(*w.sheet(a))), "2");
    for (auto& i : newPage(w, PageKind::Details, a).items) OK(!w.sheet(a)->filledCol(i.col));
    EQ(std::to_string(w.replaceAll(a, "Ann", "Zed", false, false)), "0");
    // The type can go and come back, and the history is still there
    w.deleteLines(a, false, 4, 4); EQ(titles(w, a), ""); as("Gus", 6); t.set("B1", "9"); w.addRowColumns(a); EQ(titles(w, a), "E" + four); EQ(stamps(w, a, 0), "0 Ann 6 Gus "); { const auto n = w.sheet(a)->colType.size(); w.addRowColumns(a); EQ(std::to_string(w.sheet(a)->colType.size()), std::to_string(n)); }
    // All of it is in the file
    const std::string p = (dir / "history.cells").string(), q = (dir / "history2.cells").string(); fs::remove(p); fs::remove(q); std::string err;
    OK(w.create(q, &err)); OK(w.flush(&err)); OK(w.saveCopy(p, &err));
    { Workbook v; OK(v.open(p, &err)); EQ(stamps(v, a, 0) + stamps(v, a, 1), stamps(w, a, 0) + stamps(w, a, 1)); EQ(titles(v, a), titles(w, a)); as("Hal", 7); v.setInput(a, 0, 1, "10"); v.clear(a, {1, 0, 1, 3}); OK(v.flush(&err)); EQ(err, ""); }
    { Workbook v; OK(v.open(p, &err)); EQ(stamps(v, a, 0) + stamps(v, a, 1), "0 Ann 7 Hal - - - - "); OK(!v.canUndo()); }
    // A file from before: nothing is made up for its rows, and looking doesn't change it
    auto sql = [](const std::string& p, const char* q) { sqlite3* db = nullptr; std::string o; OK(sqlite3_open(p.c_str(), &db) == SQLITE_OK); char* e = nullptr; sqlite3_exec(db, q, [](void* o, int, char** v, char**) { *static_cast<std::string*>(o) += v[0] ? v[0] : "-"; return 0; }, &o, &e); if (e) { o += e; sqlite3_free(e); } sqlite3_close(db); return o; };
    fs::remove(p); const std::string old = (dir / "history3.cells").string(); fs::remove(old); Workbook::rowColumnsByDefault = false;
    { Workbook v; OK(v.create(p, &err)); const int id = v.order()[0]; for (int c = 0; c < 6; ++c) v.setInput(id, 0, c, std::to_string(c)); v.setInput(id, 1, 0, "=SUM(A1:G1)"); v.setInput(id, 2, 0, "old"); OK(v.flush(&err)); }
    sql(p, "DROP TABLE row_log"); Workbook::rowColumnsByDefault = true;
    { Workbook v; OK(v.open(p, &err)); const int id = v.order()[0]; EQ(titles(v, id), "H=Created;I=Created By;J=Last Modified;K=Modified By;"); EQ(stamps(v, id, 0), "- - - - "); OK(!v.canUndo()); }
    EQ(sql(p, "SELECT count(*) FROM sqlite_master WHERE name='row_log'"), "0"); EQ(sql(p, "SELECT count(*) FROM sqlite_master WHERE name='column_type'"), "0");
    { Workbook v; OK(v.open(p, &err)); const int id = v.order()[0]; OK(v.saveAs(old, &err)); v.setInput(id, 2, 0, "new"); EQ(stamps(v, id, 2) + stamps(v, id, 0), "- - 7 Hal - - - - "); OK(v.flush(&err)); }
    { Workbook v; OK(v.open(old, &err)); const int id = v.order()[0]; EQ(titles(v, id), "H=Created;I=Created By;J=Last Modified;K=Modified By;"); EQ(stamps(v, id, 2), "- - 7 Hal "); v.deleteLines(id, false, 7, 4); OK(v.flush(&err)); }
    { Workbook v; OK(v.open(old, &err)); EQ(titles(v, v.order()[0]), ""); }  // taken away, they stay away
    { Workbook v; ImportReport rep; OK(importExcel(data + "/answers.xlsx", v, rep, &err)); for (int id : v.order()) OK(v.rowColumnsAt(id) >= 4 || !v.sheet(id)->rowHeld(0)); }
    Workbook::person.clear(); w.setInput(a, 20, 0, "x"); EQ(stamps(w, a, 20), "7 - 7 - ");
    Workbook::clock = nullptr; Workbook::rowColumnsByDefault = false;
}

static void linkFilter() {
    Workbook w;
    const int o = w.addSheet("Orders"), p = w.addSheet("People");
    const char* rows[][2] = {{"Ann", "yes"}, {"Smith, Jo", "no"}, {"Bob", "yes"}, {"Cy", "no"}};
    for (int r = 0; r < 4; ++r) { w.setInput(p, r, 0, rows[r][0]); w.setInput(p, r, 1, rows[r][1]); }
    ColumnType l; l.kind = Kind::Link; l.target = p; l.many = true;
    w.setColumnType(o, 0, l);
    w.setInput(o, 0, 0, "Smith, Jo, Ann");
    auto can = [&](const std::string& now = {}, int sheet = -1, int row = -1) { std::string s; for (auto& n : linkChoices(w, l, now, sheet, row)) s += "[" + n + "]"; return s; };
    EQ(can(), "[Ann][Smith, Jo][Bob][Cy]");
    View v = w.sheet(p)->view;
    v.conditions.push_back({1, Match::Is, "yes"});
    w.setView(p, v);
    EQ(can(), "[Ann][Bob]");
    EQ(can(w.display(o, 0, 0)), "[Ann][Smith, Jo][Bob]");  // a link that was there stays
    EQ(w.display(o, 0, 0), "Smith, Jo, Ann");
    w.setInput(p, 3, 1, "yes");
    EQ(can(), "[Ann][Bob][Cy]");
    EQ(can({}, p, 0), "[Bob][Cy]");  // not to itself
    v.conditions.clear();
    w.setView(p, v);
    EQ(can(), "[Ann][Smith, Jo][Bob][Cy]");
}
static void lookups() {
    namespace fs = std::filesystem; const auto dir = fs::temp_directory_path() / "cells-tests"; fs::create_directories(dir);
    T t; Workbook& w = t.wb; const int o = t.a, p = t.b;  // orders link to products
    auto type = [&](int id, int c, Kind k) { ColumnType x = w.suggestType(id, c, k); w.setColumnType(id, c, x); };
    int c = 0; for (auto* n : {"Product", "Price", "Kind", "Due", "Live", "Site"}) w.setColumnTitle(p, c++, n);
    auto row = [&](int id, int r, std::vector<std::string> v) { for (size_t i = 0; i < v.size(); ++i) w.setInput(id, r, int(i), v[i]); };
    row(p, 0, {"Pen", "1.5", "Office", "1/5/2027", "TRUE", "pen.example.com"}); row(p, 1, {"Cup, big", "4", "Home", "", "", ""}); row(p, 2, {"Lamp", "20", "Home", "2/1/2027", "TRUE", ""});
    { ColumnType m; m.kind = Kind::Currency; m.setLook({}); w.setColumnType(p, 1, m); } type(p, 2, Kind::Select); type(p, 3, Kind::Date); type(p, 4, Kind::Checkbox); type(p, 5, Kind::Url);
    w.setColumnTitle(o, 0, "Order"); w.setColumnTitle(o, 1, "Item"); w.setColumnTitle(o, 2, "Count");
    row(o, 0, {"1", "Pen", "2"}); row(o, 1, {"2", "cup, big", "1"}); row(o, 2, {"3", "", "7"}); row(o, 3, {"4", "Nope", "1"});
    ColumnType l; l.kind = Kind::Link; l.target = p; w.setColumnType(o, 1, l);
    EQ(std::to_string(w.addLookups(o, 1, {1, 2, 3, 4, 5}).size()), "5");
    auto line = [&](const Workbook& w, int r) { std::string s; for (int c = 0; c < 9; ++c) s += w.display(o, r, c) + "|"; return s; };
    EQ(line(w, 0), "1|Pen|$1.50|Office|1/5/2027|TRUE|pen.example.com|2||"); EQ(line(w, 1), "2|Cup, big|$4.00|Home||FALSE||1||"); EQ(line(w, 2), "3|||||||7||"); EQ(line(w, 3), "4|Nope||||||1||");
    EQ(w.sheet(o)->colTitle.at(2) + w.sheet(o)->colTitle.at(3) + w.sheet(o)->colTitle.at(7), "PriceKindCount"); EQ(w.lookupText(o, 2), "Price in Q1 Sales, through Item");
    OK(w.valueAt(o, 0, 2).isNumber()); w.undo(); EQ(line(w, 0), "1|Pen|2|||||||"); w.redo(); EQ(line(w, 0), "1|Pen|$1.50|Office|1/5/2027|TRUE|pen.example.com|2||");
    // They follow the other sheet, and formulas follow them
    t.set("I1", "=C1*H1"); t.set("J1", "=SUM(C:C)"); EQ(t.raw("I1") + " " + t.raw("J1"), "3 5.5");
    w.setInput(p, 0, 1, "2.25"); EQ(t.get("C1") + " " + t.raw("I1") + " " + t.raw("J1"), "$2.25 4.5 6.25"); w.undo(); EQ(t.get("C1") + " " + t.raw("I1"), "$1.50 3");
    w.setInput(p, 0, 1, "=10/4"); EQ(t.raw("C1"), "2.5"); w.setInput(p, 6, 8, "8"); w.setInput(p, 0, 1, "=I7*2"); EQ(t.raw("I1"), "32"); w.setInput(p, 6, 8, "9"); EQ(t.raw("I1"), "36"); w.undo(); w.undo(); w.undo(); w.undo(); EQ(t.raw("I1"), "3");
    w.setInput(p, 0, 1, "=1/0"); EQ(t.raw("C1"), "#DIV/0!"); w.undo();
    t.set("B1", "Lamp"); EQ(t.get("C1") + t.get("D1") + " " + t.raw("I1"), "$20.00Home 40"); t.set("B1", ""); EQ(t.get("C1") + t.get("D1"), ""); w.undo(); w.undo();
    w.setInput(p, 0, 0, "Biro"); EQ(t.get("B1") + t.get("C1"), "Biro$1.50"); w.undo();  // another name, the same row
    w.setInput(p, 3, 0, "Nope"); w.setInput(p, 3, 1, "9"); EQ(t.get("C4"), "$9.00"); w.undo(); w.undo(); EQ(t.get("C4"), "");
    { ColumnType m; m.kind = Kind::Currency; NumberLook e; e.decimals = 0; m.setLook(e); w.setInput(p, 1, 1, "4"); w.setColumnType(p, 1, m); EQ(t.get("C2"), "$4"); w.undo(); EQ(t.get("C2"), "$4.00"); }
    // Nobody types in them
    OK(w.setInput(o, 0, 2, "5").has_value()); OK(!w.setInput(o, 0, 2, "")); w.clear(o, {0, 2, 0, 2}); EQ(t.get("C1"), "$1.50"); { Cell x; x.value = Value::number(1); w.setCell(o, 0, 2, x); } EQ(t.get("C1"), "$1.50");
    w.copyCells(o, {0, 8, 0, 8}, o, 0, 2); EQ(t.get("C1"), "$1.50"); OK(!w.sheet(o)->at(0, 2).formula); w.undo(); w.fill(o, {0, 2, 0, 2}, {0, 2, 3, 2}); EQ(t.get("C2") + t.get("C4"), "$4.00"); w.undo();
    t.set("B20", "=SEQUENCE(1,3)"); EQ(t.raw("B20"), "#SPILL!"); w.undo(); EQ(line(w, 0), "1|Pen|$1.50|Office|1/5/2027|TRUE|pen.example.com|2|3|");
    OK(!canEdit(w, o, 0, 2)); for (auto& q : defaultForm(w, o).items) OK(!w.sheet(o)->lookupCol(q.col));
    // They look and sort like what they show
    OK(w.lookType(o, 3)->kind == Kind::Select && columnKind(w, o, 2) == ColumnKind::Number && columnKind(w, o, 4) == ColumnKind::Date && columnKind(w, o, 5) == ColumnKind::Bool);
    { View v; v.conditions = {{3, Match::Is, "home"}}; v.groupBy = {{3, false}}; w.setView(o, v); std::set<std::string> closed; const auto a = arrange(w, o, {}, closed); EQ(std::to_string(a.matching), "1"); OK(a.groups[0].color == w.sheet(p)->colType.at(2).options[1].color); w.setView(o, {}); EQ(columnChoices(w, o, 3)[0], "Office"); }
    // Columns and rows that move, here and there
    w.insertLines(p, false, 1, 1); EQ(t.get("C1"), "$1.50"); w.insertLines(o, false, 0, 1); EQ(t.get("D1"), "$1.50"); EQ(w.lookupText(o, 3), "Price in Q1 Sales, through Item"); w.undo(); w.undo();
    w.deleteLines(p, true, 1, 1); EQ(t.get("C1") + t.get("C2"), "$1.50"); w.undo(); w.sortRange(p, {0, 0, 2, 5}, 1, false); EQ(t.get("C1") + t.get("C2"), "$1.50$4.00"); w.undo();
    w.moveCells(p, {0, 1, kMaxRows - 1, 1}, p, 0, 9); EQ(t.get("C1"), "$1.50"); w.undo(); w.moveCells(o, {0, 1, kMaxRows - 1, 1}, o, 0, 12); EQ(t.get("C1"), "$1.50"); w.undo();
    // What is gone says so, and comes back
    w.deleteLines(p, false, 1, 1); EQ(t.raw("C1") + t.get("D1"), "#REF!Office"); EQ(w.lookupText(o, 2), ""); w.undo(); EQ(t.get("C1"), "$1.50");
    w.deleteLines(o, false, 1, 1); EQ(t.raw("B1"), "#REF!"); w.undo(); w.removeSheet(p); EQ(t.raw("C1"), "#REF!"); w.undo(); EQ(t.get("C1"), "$1.50");
    { ColumnType k; k.kind = Kind::Text; w.setColumnType(o, 1, k); EQ(t.raw("C1"), "#REF!"); w.undo(); EQ(t.get("C1"), "$1.50"); }
    w.setColumnType(o, 2, {}); EQ(t.get("C1"), "$1.50"); OK(!w.setInput(o, 0, 2, "3")); w.undo(); w.undo();  // its answers stay
    // Several links
    l = w.sheet(o)->colType.at(1); l.many = true; w.setColumnType(o, 1, l); t.set("B1", "Pen, Cup, big, Lamp"); EQ(line(w, 0), "1|Pen, Cup, big, Lamp|$1.50, $4.00, $20.00|Office, Home, Home|1/5/2027, 2/1/2027|TRUE, FALSE, TRUE|pen.example.com|2|#VALUE!|");
    OK(w.lookType(o, 3)->kind == Kind::MultiSelect); EQ(t.get("C2"), "$4.00"); OK(w.valueAt(o, 1, 2).isNumber());
    // A lookup of a lookup, one in its own sheet, and one that goes in a circle
    const int q = w.addSheet("Notes"); { ColumnType k; k.kind = Kind::Link; k.target = o; w.setColumnType(q, 1, k); } w.setInput(q, 0, 1, "2"); w.addLookups(q, 1, {2, 3}); EQ(w.display(q, 0, 2) + w.display(q, 0, 3), "$4.00Home"); w.setInput(p, 1, 1, "5"); EQ(w.display(q, 0, 2), "$5.00"); w.undo(); EQ(w.display(q, 0, 2), "$4.00");
    { const int s = w.addSheet("Staff"); row(s, 0, {"Ann", "", "x1"}); row(s, 1, {"Bo", "Ann", "x2"}); row(s, 2, {"Cy", "Bo", "x3"}); ColumnType k; k.kind = Kind::Link; k.target = s; w.setColumnType(s, 1, k); const auto at = w.addLookups(s, 1, {2, 1}); EQ(std::to_string(at.size()), "2"); EQ(w.display(s, 2, 2) + w.display(s, 2, 3) + w.display(s, 1, 2), "x2Annx1");
      const int d = w.duplicateSheet(s); w.setInput(d, 0, 4, "y1"); EQ(w.display(d, 1, 2) + w.display(s, 1, 2), "y1x1"); w.undo(); w.undo();
      w.setInput(s, 1, 4, "=C3&\"!\""); OK(w.valueAt(s, 1, 4).isError() || w.valueAt(s, 2, 2).isError()); w.undo(); EQ(w.display(s, 2, 2), "x2"); }
    // In the file
    const std::string f = (dir / "lookups.cells").string(), g = (dir / "lookups2.cells").string(); fs::remove(f); fs::remove(g); std::string err; OK(w.create(f, &err)); OK(w.flush(&err)); OK(w.saveCopy(g, &err));
    { Workbook v; OK(v.open(g, &err)); OK(v.sheet(o)->colType == w.sheet(o)->colType); for (int r = 0; r < 4; ++r) EQ(line(v, r), line(w, r)); v.setInput(p, 1, 1, "6"); EQ(v.display(o, 1, 2) + v.display(q, 0, 2), "$6.00$6.00"); OK(v.flush(&err)); }
    { Workbook v; OK(v.open(g, &err)); EQ(v.display(o, 1, 2) + v.display(q, 0, 2), "$6.00$6.00"); }
}

// Columns that change places, with all that belongs to them and all that refers to them
static void movedColumns() {
    namespace fs = std::filesystem; const auto dir = fs::temp_directory_path() / "cells-tests"; fs::create_directories(dir);
    T t; Workbook& w = t.wb; const int a = t.a, b = t.b;
    auto all = [&](int r) { std::string s; for (int c = 0; c < 8; ++c) s += w.display(a, r, c) + "|"; return s; };
    auto names = [&] { std::string s; for (auto& [c, n] : w.sheet(a)->colTitle) s += colName(c) + "=" + n + ";"; return s; };
    int c = 0; for (auto* n : {"Item", "Price", "Count", "Total", "Kind"}) w.setColumnTitle(a, c++, n);
    for (int r = 0; r < 3; ++r) { const std::string n = std::to_string(r + 1); w.setInput(a, r, 0, std::string(1, "PQR"[r])); w.setInput(a, r, 1, n); w.setInput(a, r, 2, "10"); w.setInput(a, r, 3, "=B" + n + "*$C" + n); w.setInput(a, r, 4, r ? "Home" : "Office"); }
    w.setInput(b, 0, 0, "=SUM(Budget!B:B)"); w.setInput(b, 1, 0, "=Budget!$D$3"); w.setInput(b, 2, 0, "=SUM(Budget!A1:E3)");
    const std::string sheetA = w.sheetName(a);
    EQ(sheetA, "Budget");
    // The numbers that columns get
    { std::string s; for (int k = 0; k < 7; ++k) s += std::to_string(movedCol(k, 1, 2, 3)); EQ(s, "0341256"); s.clear(); for (int k = 0; k < 7; ++k) s += std::to_string(movedCol(k, 3, 2, 1)); EQ(s, "0341256"); }
    // One to the right, and back
    int n = -1; OK(w.moveColumns(a, 1, 1, 2, &n)); EQ(std::to_string(n), "0");
    EQ(all(1), "Q|10|2|20|Home||||"); EQ(names(), "A=Item;B=Count;C=Price;D=Total;E=Kind;"); EQ(t.in("D2"), "=C2*$B2"); EQ(t.in("A1", b), "=SUM(Budget!C:C)"); EQ(t.raw("A1", b), "6");
    OK(w.moveColumns(a, 2, 1, 1, &n)); EQ(all(1), "Q|2|10|20|Home||||"); EQ(t.in("D2"), "=B2*$C2"); w.undo(); w.undo(); EQ(names(), "A=Item;B=Price;C=Count;D=Total;E=Kind;"); EQ(t.in("D2"), "=B2*$C2");
    // Several at once, a formula's own column, and past the last one
    OK(w.moveColumns(a, 3, 2, 0, &n)); EQ(std::to_string(n), "0"); EQ(all(2), "30|Home|R|3|10||||"); EQ(t.in("A3"), "=D3*$E3"); EQ(t.in("A2", b), "=Budget!$A$3"); EQ(t.raw("A2", b), "30"); EQ(t.in("A3", b), "=SUM(Budget!A1:E3)"); w.undo();
    OK(w.moveColumns(a, 0, 1, 7)); EQ(all(0), "1|10|10|Office||||P|"); EQ(names(), "A=Price;B=Count;C=Total;D=Kind;H=Item;"); EQ(std::to_string(w.sheet(a)->primary), "7"); w.undo(); EQ(std::to_string(w.sheet(a)->primary), "0"); EQ(all(0), "P|1|10|10|Office||||");
    OK(w.moveColumns(a, 9, 1, 0)); EQ(all(0), "|P|1|10|10|Office|||"); EQ(std::to_string(w.sheet(a)->primary), "1"); w.undo();
    OK(w.moveColumns(a, 0, 1, kMaxCols - 1)); EQ(w.display(a, 0, kMaxCols - 1), "P"); w.undo();
    // Nowhere to go
    OK(!w.moveColumns(a, 0, 1, -1)); OK(!w.moveColumns(a, 2, 1, 2)); OK(!w.moveColumns(a, 0, 2, kMaxCols - 1)); OK(!w.moveColumns(a, 0, 0, 1)); OK(!w.moveColumns(99, 0, 1, 1));
    // Ranges: whole, inside, pulled apart, and grown
    auto range = [&](const char* f, int from, int count, int to) { w.setInput(a, 9, 9, f); int n = 0; w.moveColumns(a, from, count, to, &n); const std::string s = t.in("J10") + " " + std::to_string(n); w.undo(); w.undo(); return s; };
    EQ(range("=SUM(B1:D3)", 1, 1, 3), "=SUM(B1:D3) 0"); EQ(range("=SUM(B1:C3)", 1, 2, 2), "=SUM(C1:D3) 0"); EQ(range("=SUM(B1:C3)", 1, 1, 2), "=SUM(B1:C3) 0");
    EQ(range("=SUM(B1:C3)", 2, 1, 3), "=SUM(B1:B3) 1"); EQ(range("=SUM(B1:D3)", 2, 1, 6), "=SUM(B1:C3) 2"); EQ(range("=SUM(B1:C3)", 3, 1, 2), "=SUM(B1:D3) 1"); EQ(range("=SUM(A1:B3)", 4, 1, 0), "=SUM(B1:C3) 0");
    EQ(range("=SUM(1:3)", 1, 1, 2).substr(0, 9), "=SUM(1:3)"); EQ(range("=SUM(C:$D)", 2, 2, 0), "=SUM(A:$B) 0"); EQ(range("=VLOOKUP(\"Q\",A1:E3,2,FALSE)", 1, 1, 2), "=VLOOKUP(\"Q\", A1:E3, 2, FALSE) 1");
    EQ(range("=RAND()+B1", 1, 1, 2), "=RAND()+C1 0");
    { w.begin(); int k = -1; OK(w.moveColumns(a, 1, 1, 2, &k)); EQ(std::to_string(k), "0"); w.commit(); EQ(names(), "A=Item;B=Count;C=Price;D=Total;E=Kind;"); w.undo(); EQ(names(), "A=Item;B=Price;C=Count;D=Total;E=Kind;"); w.redo(); EQ(t.in("D2"), "=C2*$B2"); w.undo(); }
    // Formulas that fill several cells
    t.set("G1", "=A1:B3"); EQ(t.get("H3"), "3"); w.moveColumns(a, 6, 1, 5); EQ(t.in("F1"), "=A1:B3"); EQ(t.get("F3") + t.get("G3") + t.get("H3"), "R3"); w.undo(); EQ(t.get("G3") + t.get("H3"), "R3"); w.undo();
    // What belongs to a column: type, rules, description, width, look, filter, groups, summaries, form, pages, freezing
    { ColumnType k = w.suggestType(a, 4, Kind::Select); k.rules.required = true; w.setColumnType(a, 4, k); } w.setColumnAbout(a, 4, "Where it goes"); w.setSize(a, false, 4, 4, 150); w.restyle(a, {0, 4, kMaxRows - 1, 4}, [](Style& s) { s.bold = true; }); w.setFreeze(a, 0, 1);
    { View v; v.conditions = {{4, Match::Is, "home"}}; v.groupBy = {{4, false}}; v.setSummary(1, Calc::Sum); v.setColor(4, "Home", 0x123456); w.setView(a, v); }
    { Form f = defaultForm(w, a); w.setForms(a, {f}); }
    const auto type = w.sheet(a)->colType.at(4); const auto items = w.sheet(a)->forms[0].items.size();
    { Interfaces f(1); f[0].id = 1; f[0].name = "Pages"; Page p; p.id = 1; p.kind = PageKind::Dashboard; p.sheet = a; p.colorCol = 4; p.sortCol = 1; PageItem i; i.type = PageItem::Plot; i.chart.sheet = a; i.chart.by = 4; i.chart.measures = {{}}; i.chart.measures[0].col = 1; p.items = {i}; f[0].pages = {p}; w.setInterfaces(f); }
    const Interfaces faces = w.interfaces(); const Sheet was = *w.sheet(a);
    w.moveColumns(a, 4, 1, 1, &n); EQ(std::to_string(n), "0");
    { const Sheet& s = *w.sheet(a); OK(s.colType.size() == 1 && s.colType.at(1) == type && s.colType.at(1).rules.required); EQ(s.colAbout.at(1), "Where it goes"); OK(s.colSize.at(1) == 150 && s.colSize.size() == 1); OK(w.styleAt(a, 500, 1).bold && !w.styleAt(a, 500, 4).bold && w.styleAt(a, 0, 1).bold);
      OK(s.view.conditions[0].col == 1 && s.view.groupBy[0].col == 1 && s.view.summary(2) == Calc::Sum && s.view.colors[0].col == 1); OK(s.freezeCols == 1);
      OK(s.forms[0].items.size() == items); EQ(std::to_string(s.forms[0].items[1].col) + std::to_string(s.forms[0].items.back().col), "21");
      const Page& p = w.interfaces()[0].pages[0]; EQ(std::to_string(p.colorCol) + std::to_string(p.sortCol) + std::to_string(p.items[0].chart.by) + std::to_string(p.items[0].chart.measures[0].col), "1212"); }
    w.undo(); OK(w.sheet(a)->sameLayout(was)); OK(w.interfaces() == faces); w.redo();
    const std::string f = (dir / "moved.cells").string(), g = (dir / "moved2.cells").string(); fs::remove(f); fs::remove(g); std::string err; OK(w.create(f, &err)); OK(w.flush(&err)); w.moveColumns(a, 1, 2, 3); OK(w.flush(&err)); OK(w.saveCopy(g, &err));
    { Workbook v; OK(v.open(g, &err)); OK(v.sheet(a)->sameLayout(*w.sheet(a))); OK(v.interfaces() == w.interfaces()); for (int r = 0; r < 3; ++r) for (int c = 0; c < 8; ++c) { EQ(v.display(a, r, c), w.display(a, r, c)); EQ(v.inputText(a, r, c), w.inputText(a, r, c)); } }
    // Links and lookups, on both sides
    { T u; Workbook& x = u.wb; const int o = u.a, p = u.b; x.setColumnTitle(p, 0, "Product"); x.setColumnTitle(p, 1, "Price"); x.setInput(p, 0, 0, "Pen"); x.setInput(p, 0, 1, "1.5"); x.setInput(p, 1, 0, "Cup"); x.setInput(p, 1, 1, "4");
      x.setInput(o, 0, 0, "1"); x.setInput(o, 0, 1, "Cup"); ColumnType l; l.kind = Kind::Link; l.target = p; x.setColumnType(o, 1, l); x.addLookups(o, 1, {1}); EQ(u.get("C1"), "4");
      x.moveColumns(p, 0, 1, 1); EQ(u.get("B1") + u.get("C1"), "Cup4"); EQ(std::to_string(x.sheet(p)->primary), "1"); x.setInput(p, 1, 1, "Mug"); EQ(u.get("B1") + u.get("C1"), "Mug4"); x.setInput(p, 1, 0, "5"); EQ(u.get("C1"), "5");
      x.moveColumns(o, 2, 1, 0); EQ(u.get("A1") + u.get("B1") + u.get("C1"), "51Mug"); u.set("C1", "Pen"); EQ(u.get("A1"), "1.5"); }
    // The history of the rows isn't touched, and its columns can move too
    { Workbook::rowColumnsByDefault = true; static int64_t now; now = 1798800000; Workbook::clock = [] { return now; }; Workbook::person = "Ann"; Workbook h; h.begin(); const int s = h.addSheet("Jobs"); h.commit(); h.setInput(s, 0, 0, "x"); h.setInput(s, 0, 1, "y"); const RowLog l = h.sheet(s)->logAt(0);
      now += 5000; Workbook::person = "Bo"; h.moveColumns(s, 0, 1, 1); OK(h.sheet(s)->logAt(0) == l); EQ(h.display(s, 0, 0) + h.display(s, 0, 1) + h.display(s, 0, 5), "yxAnn"); EQ(std::to_string(h.rowColumnsAt(s)), "4");
      h.moveColumns(s, 5, 1, 0); OK(h.sheet(s)->logAt(0) == l); EQ(h.display(s, 0, 0) + h.display(s, 0, 1), "Anny"); EQ(std::to_string(h.rowColumnsAt(s)), "5"); h.setInput(s, 1, 1, "z"); EQ(h.display(s, 1, 0), "Bo"); h.setInput(s, 1, 5, "w"); EQ(h.display(s, 1, 5) + h.display(s, 1, 8), "wBo");
      Workbook::rowColumnsByDefault = false; Workbook::clock = nullptr; Workbook::person.clear(); }
}

// Sheets that follow an Excel file
static void syncs() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path();
    const std::string file = (dir / "cells_sync.xlsx").string();
    std::string err;
    auto read = [&](const Sync& s, SourceTable& t) { Workbook b; return readSource(file, b, &err) && findTable(b, s, t, &err); };
    auto row = [](const Workbook& w, int s, int r, int n = 5) { std::string o; for (int c = 0; c < n; ++c) o += (c ? "|" : "") + w.display(s, r, c); return o; };
    const Table one = {{"Order ID", "Customer", "Amount", "Due"}, {"A-1", "North", "#10.5", "@46401"}, {"A-2", "South", "#20", "@46402"}, {"A-3", "East", "=10*3|30", "@46403"}};
    writeXlsx(file, {{"Orders", one}, {"Other", {{"x"}, {"#1"}}}});
    Workbook w; const int s = w.addSheet("Orders"), other = w.addSheet("Sums"); SyncResult n; SourceTable t;
    Sync y; y.path = file; y.tab = "Orders"; y.keys = {"Order ID"};
    OK(read(y, t)); EQ(err, ""); EQ(std::to_string(t.names.size()) + " " + std::to_string(t.rows.size()), "4 3"); EQ(guessKey(t), "Order ID");
    // The first time: into an empty sheet, in one step with its settings
    for (int c = 0; c < 4; ++c) { y.cols[c] = t.names[c]; }
    w.begin(); w.setSync(s, y); for (int c = 0; c < 4; ++c) w.setColumnTitle(s, c, t.names[c]); OK(w.syncRows(s, t, "orders.xlsx", "v1", n, &err)); w.commit();
    EQ(n.text(), "3 rows added"); EQ(row(w, s, 0), "A-1|North|10.5|1/14/2027|"); EQ(row(w, s, 2), "A-3|East|30|1/16/2027|"); OK(!w.sheet(s)->at(2, 2).formula); EQ(w.sheet(s)->sync.stamp, "v1"); EQ(w.sheet(s)->sync.note, "3 rows added"); OK(w.sheet(s)->sync.when > 0);
    w.undo(); OK(!w.sheet(s)->sync.on()); EQ(row(w, s, 0), "||||"); w.redo();
    // The same again is not a change
    const auto last = w.lastChange(); OK(w.syncRows(s, t, "orders.xlsx", "v2", n, &err)); EQ(n.text(), "nothing new"); OK(!n.changed()); OK(w.lastChange() == last); EQ(w.sheet(s)->sync.stamp, "v1");
    // The person's own columns stay with their rows, in any order. Formulas beside the rows go on
    w.setInput(s, 1, 4, "call them"); for (int r = 0; r < 3; ++r) w.setInput(s, r, 5, "=C" + std::to_string(r + 1) + "*2"); w.setInput(other, 0, 0, "=SUM(Orders!C:C)"); w.setInput(other, 1, 0, "=Orders!B2");
    writeXlsx(file, {{"Orders", {{"Order ID", "Customer", "Amount", "Due"}, {"A-4", "West", "#40", "@46404"}, {"A-2", "South Ltd", "#25", "@46402"}, {"A-1", "North", "#10.5", "@46401"}, {"", "Total", "#75"}}}});
    OK(read(y, t)); OK(w.syncRows(s, t, "orders.xlsx", "v3", n, &err)); EQ(n.text(), "1 row added, 1 changed. 1 row isn't in the file and stayed. 1 row of the file has nothing to tell it by and was left out");
    EQ(row(w, s, 1, 6), "A-2|South Ltd|25|1/15/2027|call them|50"); EQ(row(w, s, 2, 6), "A-3|East|30|1/16/2027||60"); EQ(row(w, s, 3, 6), "A-4|West|40|1/17/2027||80"); EQ(w.inputText(s, 3, 5), "=C4*2"); EQ(row(w, s, 4, 6), "|||||"); EQ(w.display(other, 0, 0), "105.5"); EQ(w.display(other, 1, 0), "South Ltd");
    // Rows that left go, if that is wanted, and the others keep what is beside them
    y = w.sheet(s)->sync; y.removes = true; w.setSync(s, y); OK(read(y, t));
    std::erase_if(t.rows, [](auto& r) { return r[0].value.isText() && r[0].value.str() == "A-1"; }); OK(w.syncRows(s, t, "orders.xlsx", "v4", n, &err)); EQ(n.text(), "2 rows removed. 1 row of the file has nothing to tell it by and was left out");
    EQ(row(w, s, 0, 6), "A-2|South Ltd|25|1/15/2027|call them|50"); EQ(row(w, s, 1, 6), "A-4|West|40|1/17/2027||80"); EQ(row(w, s, 2, 6), "|||||"); EQ(w.display(other, 1, 0), "South Ltd"); w.undo(); EQ(row(w, s, 0), "A-1|North|10.5|1/14/2027|");
    // Columns: moved, deleted, new in the file and gone from it
    w.moveColumns(s, 2, 1, 0); EQ(w.sheet(s)->sync.cols.at(0), "Amount"); EQ(w.sheet(s)->sync.cols.at(1), "Order ID"); w.deleteLines(s, false, 3, 1); OK(w.sheet(s)->sync.skipped.count("Due") == 1); OK(w.sheet(s)->sync.cols.size() == 3);
    writeXlsx(file, {{"Orders", {{"Report of today"}, {"Order id", "Customer", "Due", "City"}, {"A-1", "North", "@46401", "Rome"}, {"A-9", "New", "@46401", "Oslo"}}}});
    y = w.sheet(s)->sync; y.removes = false; w.setSync(s, y); OK(read(y, t)); EQ(err, ""); OK(w.syncRows(s, t, "orders.xlsx", "v5", n, &err)); EQ(n.text(), "1 row added, 1 changed, new column City. 3 rows aren't in the file and stayed. Not in the file any more: Amount");
    EQ(row(w, s, 0, 6), "10.5|A-1|North||21|Rome"); EQ(row(w, s, 4, 6), "|A-9|New||0|Oslo"); EQ(w.sheet(s)->colTitle.at(5), "City"); OK(!w.sheet(s)->colTitle.count(3));
    // Saved with the workbook
    { const std::string f = (dir / "cells_sync.cells").string(), g = (dir / "cells_sync2.cells").string(), g2 = (dir / "cells_sync3.cells").string(); fs::remove(f); fs::remove(g); fs::remove(g2); OK(w.create(f, &err)); OK(w.saveCopy(g, &err)); Workbook v; OK(v.open(g, &err)); EQ(err, ""); OK(v.sheet(s)->sync == w.sheet(s)->sync); OK(!v.sheet(other)->sync.on()); w.setSync(s, {}); OK(w.flush(&err)); OK(w.saveCopy(g2, &err)); Workbook u; OK(u.open(g2, &err)); OK(!u.sheet(s)->sync.on()); w.undo(); }
    { const int c = w.duplicateSheet(s); OK(!w.sheet(c)->sync.on()); w.undo(); }
    { Sync a; a.path = "C:\\Extracts"; a.pattern = "a \"b\" *.xlsx"; a.tab = "Ж"; a.head = 3; a.keys = {"x", "y z"}; a.skipped = {"q"}; a.removes = true; a.grows = a.automatic = false; a.stamp = "s"; a.when = 5; a.note = "n"; Sync b; b.setSettings(a.settings()); OK(a == b); }
    // What can't be synced changes nothing
    const Sheet was = *w.sheet(s);
    auto no = [&](const Table& x, const std::string& want) { writeXlsx(file, {{"Orders", x}}); EQ(read(w.sheet(s)->sync, t) ? "fine" : err, want); };
    no({{"Order ID", "Customer"}}, "It has no rows, so nothing was changed."); no({{"Customer"}, {"x"}}, "It has no column called Order ID any more, which tells the rows apart.");
    writeXlsx(file, {{"Sheet 2", one}}); OK(!read(w.sheet(s)->sync, t)); EQ(err, "It has no sheet called Orders any more.");
    { std::ofstream(file, std::ios::binary) << tinyXlsx({{"Orders", one}}).substr(0, 900); OK(!read(w.sheet(s)->sync, t)); OK(!err.empty()); }
    fs::remove(file); OK(!read(w.sheet(s)->sync, t)); OK(!err.empty());
    { SourceTable e; e.names = {"Order ID"}; e.rows = {{{}}}; OK(!w.syncRows(s, e, "", "", n, &err)); EQ(err, "None of its rows has anything in the columns that tell them apart, so nothing was changed."); }
    w.deleteLines(s, false, 1, 1); writeXlsx(file, {{"Orders", one}}); OK(read(w.sheet(s)->sync, t)); { const auto at = w.lastChange(); OK(!w.syncRows(s, t, "", "", n, &err)); OK(w.lastChange() == at); EQ(err, "The columns that tell the rows apart aren't all in this sheet any more. Choose them again in the settings."); } w.undo();
    OK(w.sheet(s)->sameLayout(was));
    // Types of columns, several keys, keys that repeat, and numbers that are words elsewhere
    { Workbook b; const int a = b.addSheet("Lines"), c = b.addSheet("Customers"); b.setInput(c, 0, 0, "North"); SourceTable x; x.names = {"Order", "Line", "State", "Who", "Paid"};
      auto r = [](double o, const char* l, const char* st, const char* who, const char* paid) { auto q = [](const char* z) { return SourceTable::Item{Value::text(z), ""}; }; return std::vector<SourceTable::Item>{{Value::number(o), ""}, q(l), q(st), q(who), q(paid)}; };
      x.rows = {r(7, "1", "Open", "north", "yes"), r(7, "2", "Closed", "Else", "no"), r(8, "1", "open", "North", "yes"), r(8, "1", "Open", "North", "yes")};
      Sync k; k.path = "f"; k.keys = {"Order", "Line"}; for (int i = 0; i < 5; ++i) k.cols[i] = x.names[i]; b.setSync(a, k);
      ColumnType sel; sel.kind = Kind::Select; sel.add("Open"); b.setColumnType(a, 2, sel); ColumnType link; link.kind = Kind::Link; link.target = c; b.setColumnType(a, 3, link); ColumnType box; box.kind = Kind::Checkbox; b.setColumnType(a, 4, box); ColumnType text; text.kind = Kind::Text; b.setColumnType(a, 0, text);
      OK(b.syncRows(a, x, "f", "1", n, &err)); EQ(n.text(), "4 rows added. 1 row of the file repeats an earlier one's key"); EQ(row(b, a, 0), "7|1|Open|North|TRUE"); EQ(row(b, a, 1), "7|2|Closed|Else|FALSE"); EQ(std::to_string(b.sheet(a)->colType.at(2).options.size()), "2"); OK(b.sheet(a)->at(0, 0).value.isText());
      OK(b.syncRows(a, x, "f", "2", n, &err)); OK(!n.changed()); std::swap(x.rows[0], x.rows[1]); x.rows[0][2].value = Value::text("Open"); OK(b.syncRows(a, x, "f", "3", n, &err)); EQ(n.text(), "1 row changed. 1 row of the file repeats an earlier one's key"); EQ(row(b, a, 1), "7|2|Open|Else|FALSE"); }
    // Without a key: in order
    { Workbook b; const int a = b.addSheet("L"); SourceTable x; x.names = {"N"}; for (int i = 0; i < 5; ++i) x.rows.push_back({{Value::number(i), ""}}); Sync k; k.path = "f"; k.cols[0] = "N"; b.setSync(a, k); OK(b.syncRows(a, x, "", "", n, &err)); x.rows.resize(3); x.rows[0][0].value = Value::number(9); OK(b.syncRows(a, x, "", "", n, &err)); EQ(n.text(), "1 row changed, 2 removed"); EQ(row(b, a, 0, 1) + row(b, a, 2, 1) + row(b, a, 3, 1), "92"); }
    // The history says which file it was, and leaves rows alone that stay as they are
    { Workbook::rowColumnsByDefault = true; static int64_t now; now = 1798800000; Workbook::clock = [] { return now; }; Workbook::person = "Ann"; Workbook h; h.begin(); const int a = h.addSheet("Jobs"); h.commit();
      SourceTable x; x.names = {"A", "B", "C", "D", "E"}; for (const char* k : {"p", "q"}) { x.rows.emplace_back(); for (int i = 0; i < 5; ++i) x.rows.back().push_back({Value::text(k), ""}); } Sync k; k.path = "f"; k.keys = {"A"}; h.setSync(a, k);
      OK(!h.syncRows(a, x, "jobs.xlsx", "", n, &err)); k.cols[0] = "A"; h.setSync(a, k); OK(h.syncRows(a, x, "jobs.xlsx", "", n, &err)); EQ(std::to_string(h.rowColumnsAt(a)), "5"); EQ(h.display(a, 0, 4) + h.display(a, 0, 6) + h.display(a, 0, 8), "pjobs.xlsxjobs.xlsx");
      now += 100; x.rows[1][1].value = Value::text("new"); const RowLog l = h.sheet(a)->logAt(0); OK(h.syncRows(a, x, "jobs-2.xlsx", "", n, &err)); EQ(n.text(), "1 row changed"); OK(h.sheet(a)->logAt(0) == l); EQ(h.display(a, 1, 6) + h.display(a, 1, 8), "jobs.xlsxjobs-2.xlsx"); h.setInput(a, 0, 1, "x"); EQ(h.display(a, 0, 8), "Ann");
      Workbook::rowColumnsByDefault = false; Workbook::clock = nullptr; Workbook::person.clear(); }
    // Many rows at once go like one after the other
    { auto fill = [](Workbook& b) { const int a = b.addSheet("A"), z = b.addSheet("Z"); for (int r = 0; r < 300; ++r) { b.setInput(a, r, 0, std::to_string(r)); if (r % 3 == 0) b.setInput(a, r, 2, "=A" + std::to_string(r + 1) + "+A5"); } b.setSize(a, true, 200, 201, 50); b.restyle(a, {250, 0, 250, kMaxCols - 1}, [](Style& s) { s.bold = true; }); b.setNameRows(a, 2); b.setInput(z, 0, 0, "=SUM(A!A10:A200)"); b.setInput(z, 1, 0, "=A!A130"); return a; };
      const std::vector<std::pair<int, int>> blocks{{1, 1}, {7, 3}, {125, 10}, {190, 30}, {299, 1}};
      Workbook p, q; const int a = fill(p), b = fill(q); p.deleteRows(a, blocks); q.begin(); for (size_t i = blocks.size(); i-- > 0;) q.deleteLines(b, true, blocks[i].first, blocks[i].second); q.commit();
      int off = 0; for (int id : p.order()) { OK(p.sheet(id)->sameLayout(*q.sheet(id))); for (int r = 0; r < 300; ++r) { for (int c = 0; c < 4; ++c) off += p.inputText(id, r, c) != q.inputText(id, r, c) || p.display(id, r, c) != q.display(id, r, c); off += p.sheet(id)->logAt(r).empty() != q.sheet(id)->logAt(r).empty(); } } EQ(std::to_string(off), "0"); EQ(std::to_string(p.sheet(a)->used().r1), "254"); p.undo(); EQ(p.display(a, 299, 0), "299"); }
    // Names of files
    EQ(patternOf("orders.xlsx"), ""); EQ(patternOf("orders-2027-01-14.xlsx"), "orders-*.xlsx"); EQ(patternOf("orders_20270114_0600 final.xlsx"), "orders_* final.xlsx"); EQ(patternOf("Q1 sales.xlsx"), ""); EQ(patternOf("14.1.2027.xlsx"), "*.xlsx"); EQ(patternOf("extract2 01-14-2027.xlsx"), "extract2 *.xlsx");
    OK(matchesPattern("Orders-2027.XLSX", "orders-*.xlsx")); OK(!matchesPattern("~$orders-1.xlsx", "orders-*.xlsx")); OK(matchesPattern("aXbXc", "a*b?c")); OK(!matchesPattern("abc", "ab")); OK(matchesPattern("", "*"));
    fs::remove(file);
}
static void syncSpeed() {
    SourceTable t; for (int c = 0; c < 12; ++c) t.names.push_back("C" + std::to_string(c));
    for (int r = 0; r < 50000; ++r) { t.rows.emplace_back(); for (int c = 0; c < 12; ++c) t.rows.back().push_back({c % 3 ? Value::number(r * c) : Value::text("row " + std::to_string(r)), ""}); }
    Workbook w; const int s = w.addSheet("Big"); Sync y; y.path = "f"; y.keys = {"C0"}; y.removes = true; for (int c = 0; c < 12; ++c) y.cols[c] = t.names[c]; w.setSync(s, y); SyncResult n; std::string err;
    auto go = [&](const char* what) { const auto a = std::chrono::steady_clock::now(); w.syncRows(s, t, "", "", n, &err); std::cout << what << " of 50,000 rows by 12: " << n.text() << ", " << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - a).count() << " ms\n"; };
    go("First sync"); go("Same again"); for (int r = 0; r < 50000; r += 100) t.rows[r][4].value = Value::number(-1); go("500 changes");
    for (int r = 49999; r >= 0; r -= 100) t.rows.erase(t.rows.begin() + r); go("500 rows gone");
}

static std::string readAll(const std::string& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static void encrypted() {
    namespace fs = std::filesystem;
    const std::string file = (fs::temp_directory_path() / "cells_encrypted.cells").string();
    fs::remove(file);
    const std::string pw = "correct horse \xC3\xA9", word = "Zanzibar-4417", mask = kMask;
    std::string err, lock;
    auto type = [](Kind k, std::string f = {}) { ColumnType t; t.kind = k; t.format = std::move(f); return t; };
    int s = 0;
    {
        Workbook w; OK(w.create(file, &err)); s = w.addSheet("Staff");
        w.setInput(s, 0, 0, "Ann"); w.setInput(s, 1, 0, "Ben"); w.setInput(s, 2, 0, "Cat");
        w.setInput(s, 0, 1, word); w.setInput(s, 1, 1, "1234.5678901"); w.setInput(s, 2, 1, "=1+1"); w.setInput(s, 0, 2, "=B1&\"!\""); w.setInput(s, 1, 2, "=COUNTA(B1:B3)");
        for (int r = 3; r < 400; ++r) w.setInput(s, r, 1, word + std::to_string(r));  // enough for pages that become free
        Condition c; c.col = 1; c.op = Match::Is; c.value = word; View v = w.sheet(s)->view; v.conditions = {c}; w.setView(s, v);
        OK(w.flush(&err)); OK(readAll(file).find(word) != std::string::npos);
        // Nothing happens without a key
        EQ(std::to_string(w.setColumnType(s, 1, type(Kind::Encrypted))), "-1"); EQ(w.display(s, 0, 1), word); OK(!w.encrypts()); OK(!w.locked());
        lock = w.newLock(pw); OK(!lock.empty()); OK(lock.find(pw) == std::string::npos);
        OK(w.setColumnType(s, 1, type(Kind::Encrypted, lock)) >= 0); OK(w.encrypts()); OK(!w.locked());
        // On screen, and for everything else
        EQ(w.reveal(s, 0, 1), word); EQ(w.editable(s, 1, 1), "1234.5678901"); EQ(w.reveal(s, 2, 1), "2"); EQ(w.display(s, 0, 1), mask); EQ(w.inputText(s, 0, 1), mask); EQ(w.display(s, 0, 2), "#VALUE!"); EQ(w.display(s, 1, 2), "3"); OK(isSealed(w.valueAt(s, 0, 1)));
        OK(!(w.valueAt(s, 3, 1) == w.valueAt(s, 4, 1))); OK(!w.canUndo()); OK(w.sheet(s)->view.conditions.empty());
        OK(w.flush(&err)); EQ(err, ""); OK(readAll(file).find(word) == std::string::npos); OK(readAll(file).find("1234.567") == std::string::npos); OK(readAll(file).find(pw) == std::string::npos);
        // Typing, with what would be a formula kept as it is. The same again is not a change
        OK(!w.setInput(s, 0, 1, "=secret")); EQ(w.reveal(s, 0, 1), "=secret"); const auto at = w.lastChange(); w.setInput(s, 0, 1, "=secret"); OK(w.lastChange() == at); w.undo(); EQ(w.reveal(s, 0, 1), word); w.redo(); EQ(w.reveal(s, 0, 1), "=secret");
        w.setInput(s, 0, 1, mask); EQ(w.reveal(s, 0, 1), "=secret"); w.setInput(s, 1, 1, ""); OK(w.valueAt(s, 1, 1).isBlank()); w.undo();
        // Locked: what is there can be cleared, but not read or written
        w.lock(); OK(w.locked()); EQ(w.reveal(s, 0, 1), mask); EQ(w.editable(s, 0, 1), mask); { const auto e = w.setInput(s, 0, 1, "x"); EQ(e ? *e : "", Workbook::kLocked); }
        EQ(std::to_string(w.setColumnType(s, 1, type(Kind::Any))), "-1"); OK(!w.unlock("wrong password")); OK(w.locked()); OK(w.unlock(pw)); EQ(w.reveal(s, 0, 1), "=secret");
        OK(w.flush(&err)); OK(readAll(file).find("secret") == std::string::npos);
    }
    {   // Closed and opened again: locked
        Workbook w; OK(w.open(file, &err)); EQ(err, ""); OK(w.locked()); EQ(w.reveal(s, 0, 1), mask); EQ(w.sheet(s)->colType.at(1).format, lock);
        // A second column takes the same lock. A new password opens both, the old one neither
        OK(w.unlock(pw)); w.setInput(s, 0, 3, "'0042"); OK(w.setColumnType(s, 3, type(Kind::Encrypted)) >= 0); EQ(w.sheet(s)->colType.at(3).format, lock);
        OK(!w.changePassword("nope nope", "another one")); OK(w.changePassword(pw, "another one")); OK(!(w.sheet(s)->colType.at(1).format == lock)); EQ(w.reveal(s, 0, 1), "=secret"); w.lock(); OK(!w.unlock(pw)); OK(w.unlock("another one")); EQ(w.reveal(s, 0, 3), "0042"); OK(!w.canUndo());
        // Back to an ordinary column: numbers only where that loses nothing
        OK(w.setColumnType(s, 1, type(Kind::Any)) >= 0); EQ(w.display(s, 0, 1), "=secret"); OK(w.valueAt(s, 1, 1).isNumber()); EQ(valueToText(w.valueAt(s, 1, 1)), "1234.5678901"); OK(w.setColumnType(s, 3, type(Kind::Any)) >= 0); EQ(w.display(s, 0, 3), "0042"); OK(!w.encrypts());
        w.undo(); EQ(w.reveal(s, 0, 3), "0042"); OK(isSealed(w.valueAt(s, 0, 3))); w.redo();
        // A cell somebody moved or changed doesn't open
        OK(w.setColumnType(s, 3, type(Kind::Encrypted, w.newLock(pw))) >= 0); { const std::string x = w.valueAt(s, 0, 3).str(); Vault v; OK(v.unlock(w.lockNow(), pw)); EQ(v.reveal(x).value_or("?"), "0042"); std::string y = x; y[y.size() - 6] = y[y.size() - 6] == 'A' ? 'B' : 'A'; OK(!v.reveal(y)); OK(!v.reveal(x.substr(0, x.size() - 8))); v.clear(); OK(!v.reveal(x)); }
        OK(w.flush(&err));
    }
    {   // The primary column moves on, unless another sheet has its texts
        Workbook w; const int a = w.addSheet("People"), b = w.addSheet("Jobs"); w.setInput(a, 0, 0, "Ann"); w.setInput(a, 0, 1, "12"); w.setInput(b, 0, 0, "x");
        lock = w.newLock(pw); ColumnType l = type(Kind::Link); l.target = a; w.setColumnType(b, 1, l); OK(!w.whyNotEncrypt(a, 0).empty()); EQ(std::to_string(w.setColumnType(a, 0, type(Kind::Encrypted, lock))), "-1"); EQ(w.display(a, 0, 0), "Ann");
        w.setColumnType(b, 1, {}); OK(w.setColumnType(a, 0, type(Kind::Encrypted, lock)) >= 0); EQ(std::to_string(w.sheet(a)->primary), "1"); w.setPrimary(a, 0); EQ(std::to_string(w.sheet(a)->primary), "1");
        // Lookups, sorting and moved rows
        w.setInput(a, 1, 0, "Bea"); w.setInput(a, 1, 1, "7"); w.setInput(b, 1, 1, "=People!A1"); EQ(w.display(b, 1, 1), "#VALUE!"); w.insertLines(a, true, 0, 1); EQ(w.reveal(a, 1, 0), "Ann"); w.moveColumns(a, 0, 1, 2); EQ(w.reveal(a, 1, 2), "Ann"); OK(w.sheet(a)->colType.at(2).kind == Kind::Encrypted);
    }
    fs::remove(file);
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "encrypted") { Workbook::rowColumnsByDefault = false; encrypted(); std::cout << passed << " passed, " << failed << " failed\n"; return failed ? 1 : 0; }
    if (argc > 1 && std::string(argv[1]) == "sync") { Workbook::rowColumnsByDefault = false; syncs(); syncSpeed(); std::cout << passed << " passed, " << failed << " failed\n"; return failed ? 1 : 0; }
    Workbook::rowColumnsByDefault = false;  // the other tests count their own columns
    rowColumns(CELLS_TEST_DATA); lookups(); linkFilter(); movedColumns(); syncs(); encrypted();
    operators(); functions(); formats(); blocks(); workbook(); titles(); abouts(); views(); types(); numbersAndLinks(); rowsToTitles(CELLS_TEST_DATA); rules(); formRules(); forms(); interfaces(); charts(); reports(); scripts(); borders(); files(); profiles(); excel(CELLS_TEST_DATA); excelBorders(CELLS_TEST_DATA);
    if (argc > 1) { speed(); reportSpeed(); syncSpeed(); }
    std::cout << passed << " passed, " << failed << " failed\n";
    return failed ? 1 : 0;
}
