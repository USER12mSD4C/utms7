sc.false

// No module globals: this object is linked straight into the C kernel and
// Wand's global-array form expects a static-base register the kernel does not
// set up. Pure locals/constants keep the mixed build safe.

fn kbdmap_init() -> u64 {
    return(0);
}

fn kbdmap_translate(u64 sc, u64 shift, u64 caps) -> u64 {
    u64 c = 0;

    if (shift != 0) {
        if (sc == 0) { c = 0; }
        else if (sc == 1) { c = 0; }
        else if (sc == 2) { c = '!'; }
        else if (sc == 3) { c = '@'; }
        else if (sc == 4) { c = '#'; }
        else if (sc == 5) { c = '$'; }
        else if (sc == 6) { c = '%'; }
        else if (sc == 7) { c = '^'; }
        else if (sc == 8) { c = '&'; }
        else if (sc == 9) { c = '*'; }
        else if (sc == 10) { c = '('; }
        else if (sc == 11) { c = ')'; }
        else if (sc == 12) { c = '_'; }
        else if (sc == 13) { c = '+'; }
        else if (sc == 14) { c = 8; }
        else if (sc == 15) { c = 9; }
        else if (sc == 16) { c = 'Q'; }
        else if (sc == 17) { c = 'W'; }
        else if (sc == 18) { c = 'E'; }
        else if (sc == 19) { c = 'R'; }
        else if (sc == 20) { c = 'T'; }
        else if (sc == 21) { c = 'Y'; }
        else if (sc == 22) { c = 'U'; }
        else if (sc == 23) { c = 'I'; }
        else if (sc == 24) { c = 'O'; }
        else if (sc == 25) { c = 'P'; }
        else if (sc == 26) { c = '{'; }
        else if (sc == 27) { c = '}'; }
        else if (sc == 28) { c = 10; }
        else if (sc == 29) { c = 0; }
        else if (sc == 30) { c = 'A'; }
        else if (sc == 31) { c = 'S'; }
        else if (sc == 32) { c = 'D'; }
        else if (sc == 33) { c = 'F'; }
        else if (sc == 34) { c = 'G'; }
        else if (sc == 35) { c = 'H'; }
        else if (sc == 36) { c = 'J'; }
        else if (sc == 37) { c = 'K'; }
        else if (sc == 38) { c = 'L'; }
        else if (sc == 39) { c = ':'; }
        else if (sc == 40) { c = '"'; }
        else if (sc == 41) { c = '~'; }
        else if (sc == 42) { c = 0; }
        else if (sc == 43) { c = '|'; }
        else if (sc == 44) { c = 'Z'; }
        else if (sc == 45) { c = 'X'; }
        else if (sc == 46) { c = 'C'; }
        else if (sc == 47) { c = 'V'; }
        else if (sc == 48) { c = 'B'; }
        else if (sc == 49) { c = 'N'; }
        else if (sc == 50) { c = 'M'; }
        else if (sc == 51) { c = '<'; }
        else if (sc == 52) { c = '>'; }
        else if (sc == 53) { c = '?'; }
        else if (sc == 54) { c = 0; }
        else if (sc == 55) { c = '*'; }
        else if (sc == 56) { c = 0; }
        else if (sc == 57) { c = ' '; }
        else if (sc == 58) { c = 0; }
    } else {
        if (sc == 0) { c = 0; }
        else if (sc == 1) { c = 0; }
        else if (sc == 2) { c = '1'; }
        else if (sc == 3) { c = '2'; }
        else if (sc == 4) { c = '3'; }
        else if (sc == 5) { c = '4'; }
        else if (sc == 6) { c = '5'; }
        else if (sc == 7) { c = '6'; }
        else if (sc == 8) { c = '7'; }
        else if (sc == 9) { c = '8'; }
        else if (sc == 10) { c = '9'; }
        else if (sc == 11) { c = '0'; }
        else if (sc == 12) { c = '-'; }
        else if (sc == 13) { c = '='; }
        else if (sc == 14) { c = 8; }
        else if (sc == 15) { c = 9; }
        else if (sc == 16) { c = 'q'; }
        else if (sc == 17) { c = 'w'; }
        else if (sc == 18) { c = 'e'; }
        else if (sc == 19) { c = 'r'; }
        else if (sc == 20) { c = 't'; }
        else if (sc == 21) { c = 'y'; }
        else if (sc == 22) { c = 'u'; }
        else if (sc == 23) { c = 'i'; }
        else if (sc == 24) { c = 'o'; }
        else if (sc == 25) { c = 'p'; }
        else if (sc == 26) { c = '['; }
        else if (sc == 27) { c = ']'; }
        else if (sc == 28) { c = 10; }
        else if (sc == 29) { c = 0; }
        else if (sc == 30) { c = 'a'; }
        else if (sc == 31) { c = 's'; }
        else if (sc == 32) { c = 'd'; }
        else if (sc == 33) { c = 'f'; }
        else if (sc == 34) { c = 'g'; }
        else if (sc == 35) { c = 'h'; }
        else if (sc == 36) { c = 'j'; }
        else if (sc == 37) { c = 'k'; }
        else if (sc == 38) { c = 'l'; }
        else if (sc == 39) { c = ';'; }
        else if (sc == 40) { c = 39; }
        else if (sc == 41) { c = '`'; }
        else if (sc == 42) { c = 0; }
        else if (sc == 43) { c = 92; }
        else if (sc == 44) { c = 'z'; }
        else if (sc == 45) { c = 'x'; }
        else if (sc == 46) { c = 'c'; }
        else if (sc == 47) { c = 'v'; }
        else if (sc == 48) { c = 'b'; }
        else if (sc == 49) { c = 'n'; }
        else if (sc == 50) { c = 'm'; }
        else if (sc == 51) { c = ','; }
        else if (sc == 52) { c = '.'; }
        else if (sc == 53) { c = '/'; }
        else if (sc == 54) { c = 0; }
        else if (sc == 55) { c = '*'; }
        else if (sc == 56) { c = 0; }
        else if (sc == 57) { c = ' '; }
        else if (sc == 58) { c = 0; }
    }

    if (caps != 0 && shift == 0 && c >= 'a' && c <= 'z') {
        c = c - 32;
    } else if (caps != 0 && shift != 0 && c >= 'A' && c <= 'Z') {
        c = c + 32;
    }

    return(c);
}
