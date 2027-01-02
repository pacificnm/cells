# Cells

A free, open source spreadsheet for the desktop. C++ and Qt, with every workbook
kept in one SQLite file. Version 0.32.

## What works

- Sheets of 1,048,576 rows by 16,384 columns, and links between sheets (`=Rates!B2`)
- 482 built-in functions, written in C++ (press F1 for the list)
- Formulas that fill several cells, such as `=SORT(FILTER(A2:B50, B2:B50>3))`, and `A1#` for all of them
- Your own functions in JavaScript, with a panel to write, test and save them
- Column types: single and multiple select with colors, long text with formatting, dates with a calendar,
  checkboxes, phone numbers, email addresses, web addresses, currency, percentages, whole and decimal
  numbers, and links to the rows of another sheet
- Lookup columns, which show other columns of the linked rows and follow every change
- Encrypted columns, which can be read only after you enter their password
- Created, Created By, Last Modified and Modified By in every sheet, filled in by Cells
- Column titles of your own in place of the letters (double-click a column header). Row 1 is a row like any other, and
  any row of names can become the titles (right-click its number)
- An assistant that answers questions about the workbook and makes changes, with Claude, OpenAI, Gemini,
  Mistral, OpenRouter, Ollama, LM Studio or anything else that speaks OpenAI's chat format
- Filters built from conditions, rows grouped by up to three columns, and a sort by as many as ten
- Forms: a page of questions for each sheet, that adds a row when it is filled in
- Interfaces: pages made from your sheets, as an overview, a calendar, cards, details or a dashboard
- Reports: sheets that each build one visual by dragging fields onto Columns, Rows, Color, Size and Label, with calculated
  fields, filters and 13 ready-made visuals, and dashboards made from them
- Sharing: several people on one network in the same workbook at once, with everyone's changes as they make them
- Borders as in Excel: 13 line styles, colors, diagonals, and drawing them with the mouse
- Fonts, colors, alignment, wrapping, number and date formats
- Copy, cut, paste, paste values, fill, sort, find and replace, freeze, resize, hide
- Columns moved to the left or right, by dragging or from the menu, with everything that refers to them
- Rows inserted above or below the ones you select
- Undo and redo for everything, across the whole workbook
- Every change is saved as you make it
- Sheets that follow an Excel file which another program replaces or adds every day
- Importing Excel workbooks (.xlsx, .xlsm, .xltx, .xltm), with the names in the first row as column titles
- Light and dark looks
- A profile with your name, email address and picture, and a default folder of your choice

Not here yet: attachments and other Airtable features, charts inside a sheet, merged cells, conditional formatting,
saving as Excel, CSV files, Windows and Mac installers, C++ add-ons.

## Install on Ubuntu

    sudo apt install ./cells_0.32.0_amd64.deb

For 64-bit Intel and AMD computers. Tried on Ubuntu 24.04. Version 0.1 was also tried on 25.10 and 26.04. Ubuntu 22.04
is too old, because its Qt is older than 6.4. `sudo apt remove cells` takes it away and
leaves your workbooks and your profile alone. To make the package yourself, build Cells and then run
`cpack -G DEB` in the build folder.

## Build and run

You need CMake 3.21, a C++20 compiler, Qt 6.4 or later (Widgets, Network, Svg and WebSockets), SQLite 3.37
or later, zlib and libsodium. Without WebSockets, add `-DCELLS_SHARING=OFF`: Cells then has no Share and Join. QtKeychain is optional: without it, API keys are forgotten when Cells closes. CMake downloads QuickJS-ng, which runs the JavaScript functions.

**Linux (Ubuntu 24.04)**: built and tested here.

    sudo apt install build-essential cmake ninja-build qt6-base-dev libqt6svg6-dev qt6-websockets-dev qt6-wayland libsqlite3-dev zlib1g-dev libsodium-dev qtkeychain-qt6-dev
    cmake -G Ninja -B build
    cmake --build build
    ./build/src/app/cells

**Mac**: not tried yet.

    brew install cmake ninja qt sqlite libsodium
    cmake -G Ninja -B build -DCMAKE_PREFIX_PATH="$(brew --prefix qt);$(brew --prefix sqlite)"
    cmake --build build
    open build/src/app/cells.app

**Windows 10 or 11, 64-bit**: version 0.20.0 was built and tested on Windows 11 with Visual Studio Build Tools 2022, Qt 6.8.3
and the libraries from step 3. Building with QtKeychain (step 4) hasn't been tried there. All the tools can be used free for
an open source project.

1. Install Git and Visual Studio 2022 Build Tools, 17.5 or later, with the "Desktop development with C++" workload. It
   brings the compiler, CMake and Ninja. In a terminal:

       winget install Git.Git
       winget install Microsoft.VisualStudio.2022.BuildTools --override "--add Microsoft.VisualStudio.Workload.VCTools --includeRecommended --passive --wait"

2. Install Qt with the [Qt online installer](https://doc.qt.io/qt-6.8/qt-online-installation.html), which asks for a free Qt
   account. Choose a custom installation and, under Qt 6.8 or later, "MSVC 2022 64-bit" and, under Additional Libraries, "Qt WebSockets". The steps below assume 6.8.3
   in `C:\Qt`, so change the version in them if yours differs.

3. Open "x64 Native Tools Command Prompt for VS 2022" from the Start menu and use it for everything that follows. Get
   SQLite, zlib and libsodium with vcpkg:

       git clone https://github.com/microsoft/vcpkg C:\vcpkg
       C:\vcpkg\bootstrap-vcpkg.bat
       C:\vcpkg\vcpkg install sqlite3:x64-windows zlib:x64-windows libsodium:x64-windows

4. Build QtKeychain. This is optional: it keeps API keys in the Windows Credential Manager.

       cd /d %USERPROFILE%
       git clone --branch v0.14.0 https://github.com/frankosterfeld/qtkeychain
       cmake -G Ninja -S qtkeychain -B qtkeychain\build -DCMAKE_BUILD_TYPE=Release -DBUILD_WITH_QT6=ON -DBUILD_TRANSLATIONS=OFF -DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64 -DCMAKE_INSTALL_PREFIX=C:/qtkeychain
       cmake --build qtkeychain\build --target install

5. Build Cells and start it. The `set PATH` line lets Windows find Qt, and lasts until you close the prompt.

       git clone https://github.com/pacificnm/cells
       cd cells
       cmake -G Ninja -B build -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/msvc2022_64;C:/qtkeychain" -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
       cmake --build build
       set PATH=C:\Qt\6.8.3\msvc2022_64\bin;C:\qtkeychain\bin;%PATH%
       build\src\app\cells.exe

6. To start Cells without that prompt, gather it and its libraries in a folder of its own, then open `dist\cells.exe`.
   Leave out the `qt6keychain.dll` line if you skipped step 4. There is no Windows installer yet.

       mkdir dist
       copy build\src\app\cells.exe dist
       copy build\src\app\*.dll dist
       copy C:\qtkeychain\bin\qt6keychain.dll dist
       windeployqt --release dist\cells.exe

**Tests**, on any system:

    ctest --test-dir build --output-on-failure

On Windows, run them in the prompt from step 5, after this line:

    set QT_PLUGIN_PATH=C:\Qt\6.8.3\msvc2022_64\plugins

## Your profile and preferences

The first time Cells starts, it asks for your name and email address. A picture is optional. **Profile** in the File
menu changes them later. They stay on your computer, and the assistant
doesn't see them. Only people you share a workbook with see your name.

**Preferences** (Ctrl+,) holds your default folder, which is `My Cells` in your documents until you choose another. New
workbooks are saved there unless you pick another place. A workbook that has no name yet is kept among the drafts, as before.

The folder also holds `profile.db`, a small SQLite file with your profile and how you like Cells to look: light or dark, the zoom,
and the panel on the right. Those are remembered when you change them, and new windows start with them. If you choose
another folder, `profile.db` is copied there and your workbooks stay where they are. Where the window was, recent files
and the assistant's settings belong to the computer, and aren't in it.

## Share a workbook

Several people on the same network can work in one workbook at the same time. Everyone needs the same version of Cells.

1. Open the workbook and choose **Share** in the File menu, then **Share this workbook**.
2. Choose whether the person can edit or only view, copy the invite, and send it to them.
3. They choose **Join a shared workbook** in the File menu and paste it. There is no account, and no server in between.

Everybody gets a copy of the whole workbook, named "(shared)", in their default folder. Cells keeps the copies the same: each change
goes to the others as it is made. The cell each person is in has a colored outline, and their initials are at the top right.

- The workbook belongs to the computer that shares it. While it is closed there, the others can read their copy, and change it
  again as soon as it is back. Cells reconnects by itself, also after you close and open the workbook.
- If two people change the same cell, the change that reaches the host last stays. If you type in a row that somebody is just
  deleting, it isn't saved, and Cells says so.
- Undo takes back your own changes, and leaves cells that somebody else has changed since.
- Sorts, filters and groups are your own. **Use this sort, filter and grouping for everyone** in the Data menu gives them to the others.
- While the person who shares has a question from Cells open, such as the Column type window, changes from others wait until it is closed.
- A workbook's own functions are off on each computer until that person allows them, and again after somebody changes them.
- The Share window lists who has access. Removing somebody also cancels the invite they used, so they can't come back with it.

An invite holds the addresses and the name of your computer and a secret key. Anyone on the network who has it can join, so send
it only to the people you mean. Everything that goes over the network is encrypted with keys made from that secret. The secrets
are kept in a file only you can read, and not in the workbook.

If nobody can join, a firewall on the computer that shares may be in the way. The Share window shows the TCP port that it has to
let in, usually 47821. Windows asks about this the first time: allow private networks. With `ufw` on Ubuntu, it is `sudo ufw allow 47821/tcp`.
Guest networks in offices and cafes often keep computers apart, and then sharing can't work. Sharing over the internet isn't here yet.

## Your own functions

Open the Functions panel (Ctrl+Shift+F), write a function, try it, and save it:

```js
cells.defineFunction({
  name: "MYTAX",
  description: "Sales tax on an amount",
  params: [
    { name: "amount", type: "number" },
    { name: "rate", type: "number", default: 0.08 }
  ],
  run(amount, rate) {
    return cells.call("ROUND", amount * rate, 2);
  }
});
```

Then use `=MYTAX(B2)` in any cell. Types are `number`, `text`, `boolean`, `range` and `any`.
A function can't read files or use the internet, and is stopped after 2 seconds. Functions
that arrive in someone else's workbook stay off until you turn them on.

## The assistant

Open it with **Assistant** in the toolbar (Ctrl+Shift+A) and choose a provider. Most need an API key from
their website and charge for use. Ollama and LM Studio run models on your own computer, free, and your cells
stay there. The model has to support tools; bigger ones make fewer mistakes.

It can read cells, write values and formulas, format, sort, filter and group, and add or change rows, columns
with their types, rules, links and lookups, and sheets. It can also make and change forms, interfaces with all
their kinds of pages, reports, calculated fields, dashboards and custom functions, and show them to you when they
are ready. It can't open files or websites, add pictures or change the app's settings. One click on **Undo these
changes** takes back everything an answer changed. Turn on **Ask before changing** to approve each change first.

Each question sends the names of the sheets, which cells are in use, the names of the open sheet's columns, what is selected or which
form, page or report is showing, and then the cells, forms, pages and reports the model asks to read. API keys are kept in the system's password store, never in a workbook or a settings file.
Chats aren't saved. The default Claude model, Claude Opus 5.6, needs an Anthropic account that allows 30-day data
retention.

Everything it can do takes about 12,000 tokens in each question. For Ollama set **Memory** to 32,000 tokens or more if
your computer can take it. At 16,000 the assistant gets shorter explanations, and below that it only works with cells,
columns and sheets.

To try the assistant with a real local model: `CELLS_OLLAMA=<model> ./build/src/app/ui_tests assistantLive`.

## Column types

Right-click a column header and choose **Column type**. An icon in the header shows the type; click it to
change it later. What the column already holds is converted where it can be, and options for a select are
made from it. Nothing is thrown away: a cell that doesn't fit keeps what it holds and gets a red corner, or
a gray tag in a select. The column can go back to **Anything** at any time.

- **Single select, Multiple select**: type to find an option or add a new one. Options have a color, a name
  and an order, which sorting and grouping follow. Renaming an option renames it in the cells.
- **Single line text**: kept exactly as typed, so 007 stays 007 and 1/2 is not a date. A line break becomes a space. Text that is too long for the cell ends in dots.
- **Long text**: opens an editor with bold, italic, underline, strikethrough, headings, lists and links.
  Formulas and searches see the plain text.
- **Date**: double-click or use the button in the cell for a calendar, or type a date, `today` or `1/5`.
- **Checkbox**: click it or press Space. Formulas see TRUE and FALSE. An empty box counts as not checked in filters.
- **Currency**: choose the symbol or type your own, the decimal places, and how negative amounts look: a minus sign or brackets, in red or not.
- **Percent, Decimal number**: choose the decimal places. In a percent column, typing 45 gives 45%.
- **Whole number**: a number with decimals keeps them and gets a red corner. Nothing is rounded.
- **Link to another sheet**: choose rows of another sheet by the name in its primary column. A new name adds a row there. Ctrl+click a link to go to its row. When a name changes in that sheet, the links change with it.
  If that sheet has a filter on, only the rows it shows can be chosen. Links that were already made stay.
- **Lookup**: shows another column of the linked rows. See below.
- **Encrypted**: text that can be read only after you enter a password. See below.

Every sheet has a **primary column**, marked with a key: the first one, until you right-click another column header and
choose **Make this the primary column**. If two rows have the same name, links go to the first. A name worked out by a
formula can be linked to, but links don't follow it when the answer changes.
- **Phone number**: ten-digit numbers are written the way you choose. Numbers that start with + stay as typed.
- **Email, URL**: Ctrl+click, or the button in the cell, opens them. Only web and email addresses are ever opened.

Formulas work in typed columns too.

### Moving columns

Click a column header, hold the mouse still for a moment until the pointer becomes a closed hand, and drag the column to
its new place. A line shows where it will go, and Esc leaves it where it was. Dragging without holding first selects
several columns, as before; hold any one of the selected headers to move them together. **Move left** and **Move right**
in the header's right-click menu move the selected columns by one place.

The title, type, rules, description, width and formatting go along. Formulas, filters, groups, summaries, links, lookups,
forms and pages keep using the same columns. Some formulas depend on the order itself: `=SUM(B:C)` can't follow a
column that leaves the two, and `VLOOKUP` counts columns. Cells says how many answers changed, and Undo takes the move back.

### Encrypted columns

Right-click a column header, choose **Column type** and then **Encrypted**. The first time, you choose a password of at least 8
characters, and it opens every encrypted column of the workbook. Cells makes the key from it and keeps neither: when the
workbook is opened again its encrypted columns show dots, until you double-click a cell or choose **Data > Unlock encrypted
columns** and enter the password. **Lock encrypted columns** hides them again before you close the workbook. **Change
encryption password** is in the same menu.

- **A forgotten password can't be recovered**, by you or anyone else.
- The cells are encrypted in the file, in the undo history and in what is sent when you share the workbook. Other people who share
  it need the password too, and have to have Cells 0.32 or later.
- Formulas, lookups, sorting, groups, reports, search and the assistant never get what the cells say, also while you can read it.
  Filters can only ask whether a cell is empty.
- Encrypting a column clears the undo history and cleans the old text out of the file. It can't reach copies of the workbook you
  made before, the Excel file the data came from, or what a disk still holds of files that were deleted or replaced.
- While the columns are unlocked, the key and what is on screen are in the computer's memory, and what you copy is readable on the
  clipboard.
- Titles, which cells are empty, and about how long each text is can be seen without the password. Someone who can change the file
  can't read or make up texts, but could swap or remove encrypted cells.
- Cells before 0.32 doesn't open a workbook with encrypted columns.
- The cells are encrypted with XChaCha20-Poly1305 and the key is made with Argon2id, both from libsodium.

### Lookup columns

Once a column links to another sheet, lookup columns can show more about the linked rows, such as the price and the kind of
the product in each order. Tick them under **Also show from that sheet** when you make the link, or right-click the link
column's header later and choose **Add lookup columns**. They are also in the list of types, as **Lookup**.

- They can only be read. To change a value, change it in the sheet it comes from, and every lookup follows.
- They look, sort, filter and group like the column they show. Formulas can use them.
- With several links in one cell, all the values show, with commas between them.
- Forms don't ask for them, and pages show them but don't change them.
- If the link column or the column they show is deleted, they say `#REF!` until you choose another one.

### Who added a row, and when

Every sheet has four columns that Cells fills in: **Created**, **Created By**, **Last Modified** and **Modified By**. The
names come from your profile. Filters, groups, sorting, formulas and charts work with them like with any other column, but
nobody can type over them, and forms don't ask for them.

- They stay after your own columns. Typing or pasting into the first of them, or to the right of them, moves them along.
  So does giving a column on their right a title or a type.
- A change is something typed, pasted, filled or cleared in the row. Formatting, sorting, moving rows and a formula's new
  answer are not. Undo takes the change back here too. An empty row has no history.
- The columns can be hidden or deleted like others. Rows are recorded anyway, so **Insert > Row history columns**, or
  choosing the type for a column of your own, brings everything back.
- A workbook from before 0.20 gets the columns when you open it. Cells doesn't know who added its rows or when, so those
  cells stay empty until somebody changes the row, which fills in the last two. Rows from Excel count as added when they were imported.
- A sheet doesn't get them by itself if a formula refers to whole rows of it. To turn them off for new and older sheets, use **File > Preferences**.
- The name is saved as it was at the time. It is what the profile says, not proof of who it was.

### Rules

Every column can be **required**, and each type has rules of its own, in the same window:

| Type | Rules |
| --- | --- |
| Single line text, long text | fewest and most characters |
| Numbers, currency, percent, Anything | smallest and largest number |
| Date | earliest and latest (a date, or `today`) |
| Phone number | has to look like one, fewest and most digits |
| Email, URL | has to look like one, only some domains |
| Checkbox | required means that it has to be checked |
| Multiple select, several links | fewest and most choices |

A single select or link always has to be one of its options or rows. A cell that breaks a rule keeps what it holds and gets a
red corner; point at it or select it to read why. A required cell counts as missing only in rows that hold something.
Forms use the same rules and don't take an answer that breaks one. In a file from 0.14, limits that were set on a form's
questions move to the columns.

### Descriptions

Every column can have a description: what belongs in it, or where it comes from. Right-click the header and choose **Add
description**, or use the Format menu. The header gets a small **i**: point at it, or anywhere on the header, to read the
description, and click the i to change it. Forms show it under the question unless the question has help text of its own,
and pages in Interfaces that show a whole row have the same i beside the column's name. It can be 2,000 characters long.

## Borders

The **Borders** button repeats the last border you used; its arrow opens the same choices as Excel's.
Ctrl+Shift+7 draws a line around the selection and Ctrl+Shift+- takes all lines away.

- **Draw border**, **Draw border grid** and **Erase border** work with the mouse: drag along an edge for one line,
  or across cells for a box. Esc stops.
- **Line color** and **Line style** are used for everything you add afterwards.
- **More borders** shows the edges of the selection. Click them to add or remove lines, diagonals too.

An edge belongs to both cells next to it. Where two imported cells disagree, the heavier line shows. Sorting
leaves borders where they are, as Excel does.

## Sort, filters and groups

**Sort**, above the grid, shows the rows in the order of a column. Add more columns to decide between rows that are the same
in the first, and use the arrow to put one earlier. Each has its own direction, and empty cells come last. The order follows
every change: a row you change or add goes to its place when you leave it. With groups, the rows are sorted inside each group.

**Filter** shows only the rows that match your conditions. Match all of them or
any of them, and add a condition group to mix the two. Text, numbers, dates and TRUE/FALSE
columns each have their own comparisons, and dates understand words such as `today`, `3 days ago`
and `the past week`. A condition with no value yet is left out.

**Group** puts rows with the same value together under a heading with a count. Click a heading to
close or open it. Each group gets its own color, which its rows carry along their left edge. Right-click
a heading to choose another one. After twelve groups the automatic colors start again.

Each group ends with a summary row. Click a column in it to choose what it shows: sum, average, median,
min, max, range or standard deviation for numbers, the earliest, latest and days between for dates, how many
are checked for check boxes, and for most columns how many cells are filled, empty or different. The choice counts for every
group, uses only the rows that match the filter, and still shows when the group is closed. Summaries aren't cells, so formulas
can't refer to them. The Group box and the **Data** menu can hide the rows.

None of the three moves or deletes anything: row numbers stay with their rows, and formulas give the same
answers. Copying, clearing, filling, formatting and deleting rows leave hidden rows alone. Formatting a
whole column covers all of it. **Move rows into order** in the **Data** menu, also in the toolbar, is the one that
moves the cells themselves: whole rows, hidden ones too. A row you
are filling in stays where it is until you leave it. The rules are saved with the sheet and can be
undone. Which groups are closed isn't saved. `SUBTOTAL` doesn't skip rows that a filter hides.

## Syncing with an Excel file

When another program writes its data to an Excel file, a sheet can follow that file. Choose **Data > Sync with an Excel
file** and pick the file. Cells copies its rows into a sheet, and does it again whenever the file changes.

- **Which file**: always the same one, or the newest file in the folder with a name such as `orders-*.xlsx`. Cells
  suggests the second when the name has a date in it.
- **Columns**: all of them, or those you tick. They go to new columns, or to columns that the sheet already has,
  also links to another sheet. Lookup columns are in gray in the list, because Cells fills them in through their link.
- **Tells rows apart**: a column that is different in every row, such as an order number, or several that are together. Cells
  finds each row again by it, updates what changed and adds new rows at the bottom. Without one, each sync replaces all rows in order.
- **Rows that are no longer in the file** stay, or are deleted if you choose so.

It goes one way: the file is never changed. Your own columns beside the data (notes, formulas, links) stay with their rows,
and formulas continue in new rows. What you type in a column that comes from the file is replaced by the next sync. Column types
work as usual, so a status can become a single select.

Cells looks at the file every 10 seconds while the workbook is open, and when you open it. Nothing syncs while Cells is
closed. A file that is still being written, is damaged, has no rows or lost the column that tells rows apart changes nothing,
and the bar above the sheet says why. Every sync is one step that **Undo** takes back. **Modified By** says which file changed a row.

The path of the file is saved in the workbook. On another computer, or in a workbook that somebody sent you, the file isn't
read until you choose **Turn on**. In a shared workbook, the computer that shares it does the syncing. Only Excel files
(.xlsx, .xlsm) for now.

## Forms

The **+** under the last row, at the left edge, opens the sheet's form, and so does the **Forms** menu
(Ctrl+Shift+M). Filling it in adds a row. A sheet starts with a form that asks about every column. Columns that a formula works out aren't asked: the formula of the row
above continues in the new row. The form takes the place of the sheet, or of the interface it was opened from, and **Back** or
Esc returns there. After **Submit** it shows a message, with a button to add a new record and one to close the form.

**Edit form** opens the designer. Click or drag columns onto the form, drag questions to reorder them, and drop one on the
right end of another to put them side by side, up to four on a line.

- **Questions**: their own words and help text, filled in from the start, locked, a drop-down or a list, only
  some of a select's options. Required and all limits come from the column's rules; **Change** opens them.
- **Conditions**: a question or a whole section shows only when answers above it match. What isn't shown isn't saved.
- **Links**: as in the sheet, only the rows that the other sheet's filter shows, and a button to add a row there with that sheet's form.
- **The form**: title, formatted description, cover picture, logo, sections with colors, the words on the button and the
  message afterwards.

A sheet can have up to 50 forms. Right-click the + to choose one. Nothing typed into a form becomes a formula. A row added to
another sheet from inside a form stays, even if the form is then closed. Forms can't be shared as web links, because Cells
has no server: they are filled in by whoever has the workbook open.

## Interfaces

**Interfaces** in the menu bar shows pages made from your sheets. An interface is a named set of pages, and a workbook can
have several. **Edit**, at the bottom left, opens the settings of the page and lets you add pages. Right-click a page to
rename, move, copy or delete it. There are five kinds of page:

- **Overview**: a front page with a title, words, a cover picture, a logo, and links to other pages and to websites, in groups.
- **Calendar**: rows on the days in a date column, for a month, two weeks, a week, three days or a day. With a second date
  column a row covers several days. Drag a row to another day, or use the + on a day to add one there.
- **Cards**: each row is a card with the columns you choose, colored by a single select column.
- **Details**: a list of rows, with everything about the one you pick beside it, in sections and up to four fields on a line.
- **Dashboard**: report sheets side by side; see [Reports](#reports).

While you edit, what is on the page is listed at the left and the settings are at the right, in tabs: one for what you clicked,
one for the rows it shows and one for the page itself. A details page is arranged like a form. Click a field at the left to add
it, or drag it to its place; drop a field at the right of another to put them on one line. Each field can have its own label,
help text and width, and can be locked. **Conditions** show a field or a whole section only for the rows that match, by any
column of the sheet.

A section of a details page and a group or text on an overview or dashboard can have a background color, under **Edit**. It is the
same choice as for the sections of a form, and covers everything up to the next section.

Every page of rows has its own filter, order and fields, and doesn't touch the filter of the sheet. Clicking a card or a row
in a calendar opens it at the side, where it can be changed unless the page is set to only show. Changes go straight to
the sheet, and Undo works for them and for the pages themselves. What is typed in a page is never a formula, and columns
that a formula works out can only be read. Pages can't be shared as web links, because Cells has no server.

## Reports

**Reports** in the menu bar opens the report sheets. Each one shows one thing: a chart, a table or a number. The finished
sheets go together on dashboards.

### Building a report sheet

The fields of the sheet are at the left: those to group by are blue, and numbers are green. Drag them onto the shelves, or
double-click one to put it where it suits. Every shelf also has a + with the same choices.

- **Columns** and **Rows**: a field to group by makes headings, and a number makes an axis. Several fields go inside each other.
- **Marks**: what is drawn, from bars, lines and areas to squares, circles, text and pies. Automatic picks one that suits the
  fields. Drop a field on **Color**, **Size**, **Label**, **Detail** (a mark for each of its values) or **Tooltip**.
- **Filters**: choose values from a list, or a range of numbers or dates. Dates can be words such as `today` or `30 days ago`.
  A number from the list of fields filters rows; a total from a shelf filters marks.
- **Show as**: 13 ready-made visuals for the fields that are there. Trying them all loses nothing. Those that need other
  fields are gray, and say what they need.

Click a field on a shelf for its menu: sum, average and so on, dates by day, week, month, quarter or year, numbers in ranges,
the order, only the largest few, or another shelf. Delete takes it off, and so does dragging it onto the chart.

Click a mark to see its rows. The dots at the top right show or copy the numbers as a table, and copy or save the visual as a
picture.

### Calculated fields

A calculated field is a formula with fields in place of cells, and uses the same functions as the cells do:

    ([Price] - [Cost]) * [Count]
    IF([Amount] > 1000, "Large", "Small")
    SUM([Amount]) / SUM([Hours])

The first two have an answer for each row. The last one has an answer for each mark, from all of its rows, because its fields are
inside functions that add up. Calculated fields can use each other. They follow when a column gets another title or moves. They belong
to reports, and add nothing to the sheet.

### Dashboards

A dashboard is a page of [interfaces](#interfaces) with report sheets and text. A new one starts with the report sheets of the sheet
you choose, or with a few suggested ones if there are none. Choose **Edit**, then click one to change its width, height and title, drag it
to another place, or open it to change what it shows. A change to a report sheet shows on every dashboard that has it.

A filter with **Show it on dashboards** gets a button at the top of the page. What people choose there counts for all report sheets
of the same data, and isn't saved.

To filter several report sheets at once, also when their rows come from different sheets, choose **Edit** and then **Filter for the
whole dashboard**. Choose what to filter by, such as a date. Cells looks for the column that goes with it in every other sheet on the
page, such as Due in one and Paid on in another, and you can choose a different one, leave a sheet out, or untick single report
sheets. The button that this adds can start with everything or with what you choose, such as this month. It takes the place of the
filters that report sheets show here on the same column. Their other filters still count.

Charts on dashboards from before version 0.26 stay as they were. **Make it a report sheet** turns one into a report sheet.

## Importing from Excel

Choose File > Import Excel workbook, or just open the file. Cells makes a new workbook from it
and never changes the Excel file. Sheets, values, formulas, number formats, fonts, colors,
borders, sizes, hidden rows and frozen panes come along. Named cells and table columns in
formulas turn into plain references.

A formula that Cells can't work out keeps the value Excel last showed. Every other answer is
checked against Excel's. A list after the import names each formula that was frozen or came
out different, and what was left behind, such as charts, pictures and merged cells.
Password-protected files, .xls and .xlsb have to be saved as .xlsx in Excel first.

## Where things are

- `src/core`: formulas, sheets, undo, saving and JavaScript. No Qt.
- `src/app`: the window, grid and panels.
- `src/core/sharing.cpp` keeps copies of a workbook the same. `src/app/sharenet.cpp` is the network part.
- `tests`: `core_tests` for the core, `share_tests` for several people changing things at random, `ui_tests`, which drives
  the real window, and `sharing_tests`, where windows share a workbook.

New workbooks are drafts in the app's data folder until you choose File > Save as.

MIT license. Qt is used under the LGPL.
