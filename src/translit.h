/* AmiWave: letters AmiWave's Latin-1 fonts lack, spelled in Latin ones.
   Generated: Latin Extended-A (U+0100-017F) to its base letter; Cyrillic
   and Greek transliterated. aw_translit() writes up to 4 characters. */
#ifndef AW_TRANSLIT_H
#define AW_TRANSLIT_H

static const char aw_latin_a[129] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";

static const struct { unsigned short cp; char s[5]; } aw_tl[174] = {
    {0x0386,"A"},{0x0388,"E"},{0x0389,"I"},{0x038A,"I"},{0x038C,"O"},{0x038E,"Y"},
    {0x038F,"O"},{0x0390,"i"},{0x0391,"A"},{0x0392,"V"},{0x0393,"G"},{0x0394,"D"},
    {0x0395,"E"},{0x0396,"Z"},{0x0397,"I"},{0x0398,"Th"},{0x0399,"I"},{0x039A,"K"},
    {0x039B,"L"},{0x039C,"M"},{0x039D,"N"},{0x039E,"X"},{0x039F,"O"},{0x03A0,"P"},
    {0x03A1,"R"},{0x03A3,"S"},{0x03A4,"T"},{0x03A5,"Y"},{0x03A6,"F"},{0x03A7,"Ch"},
    {0x03A8,"Ps"},{0x03A9,"O"},{0x03AA,"I"},{0x03AB,"Y"},{0x03AC,"a"},{0x03AD,"e"},
    {0x03AE,"i"},{0x03AF,"i"},{0x03B0,"y"},{0x03B1,"a"},{0x03B2,"v"},{0x03B3,"g"},
    {0x03B4,"d"},{0x03B5,"e"},{0x03B6,"z"},{0x03B7,"i"},{0x03B8,"th"},{0x03B9,"i"},
    {0x03BA,"k"},{0x03BB,"l"},{0x03BC,"m"},{0x03BD,"n"},{0x03BE,"x"},{0x03BF,"o"},
    {0x03C0,"p"},{0x03C1,"r"},{0x03C2,"s"},{0x03C3,"s"},{0x03C4,"t"},{0x03C5,"y"},
    {0x03C6,"f"},{0x03C7,"ch"},{0x03C8,"ps"},{0x03C9,"o"},{0x03CA,"i"},{0x03CB,"y"},
    {0x03CC,"o"},{0x03CD,"y"},{0x03CE,"o"},{0x03D0,"v"},{0x03D1,"th"},{0x03D5,"f"},
    {0x03D6,"p"},{0x03F0,"k"},{0x03F1,"r"},{0x03F5,"e"},{0x0400,"E"},{0x0401,"Yo"},
    {0x0402,"Dj"},{0x0403,"G"},{0x0404,"Ye"},{0x0405,"Dz"},{0x0406,"I"},{0x0407,"Yi"},
    {0x0408,"J"},{0x0409,"Lj"},{0x040A,"Nj"},{0x040B,"C"},{0x040C,"K"},{0x040D,"I"},
    {0x040E,"U"},{0x040F,"Dz"},{0x0410,"A"},{0x0411,"B"},{0x0412,"V"},{0x0413,"G"},
    {0x0414,"D"},{0x0415,"E"},{0x0416,"Zh"},{0x0417,"Z"},{0x0418,"I"},{0x0419,"Y"},
    {0x041A,"K"},{0x041B,"L"},{0x041C,"M"},{0x041D,"N"},{0x041E,"O"},{0x041F,"P"},
    {0x0420,"R"},{0x0421,"S"},{0x0422,"T"},{0x0423,"U"},{0x0424,"F"},{0x0425,"Kh"},
    {0x0426,"Ts"},{0x0427,"Ch"},{0x0428,"Sh"},{0x0429,"Shch"},{0x042A,""},{0x042B,"Y"},
    {0x042C,""},{0x042D,"E"},{0x042E,"Yu"},{0x042F,"Ya"},{0x0430,"a"},{0x0431,"b"},
    {0x0432,"v"},{0x0433,"g"},{0x0434,"d"},{0x0435,"e"},{0x0436,"zh"},{0x0437,"z"},
    {0x0438,"i"},{0x0439,"y"},{0x043A,"k"},{0x043B,"l"},{0x043C,"m"},{0x043D,"n"},
    {0x043E,"o"},{0x043F,"p"},{0x0440,"r"},{0x0441,"s"},{0x0442,"t"},{0x0443,"u"},
    {0x0444,"f"},{0x0445,"kh"},{0x0446,"ts"},{0x0447,"ch"},{0x0448,"sh"},{0x0449,"shch"},
    {0x044A,""},{0x044B,"y"},{0x044C,""},{0x044D,"e"},{0x044E,"yu"},{0x044F,"ya"},
    {0x0450,"e"},{0x0451,"yo"},{0x0452,"dj"},{0x0453,"g"},{0x0454,"ye"},{0x0455,"dz"},
    {0x0456,"i"},{0x0457,"yi"},{0x0458,"j"},{0x0459,"lj"},{0x045A,"nj"},{0x045B,"c"},
    {0x045C,"k"},{0x045D,"i"},{0x045E,"u"},{0x045F,"dz"},{0x0490,"G"},{0x0491,"g"},
};

/* the Latin letters for code point cp: their number (0: none known) */
static int aw_translit(unsigned long cp, char *out)
{
    int lo = 0, hi = (int)(sizeof(aw_tl) / sizeof(aw_tl[0])) - 1, n = 0;
    if (cp >= 0x100 && cp < 0x180) { out[0] = aw_latin_a[cp - 0x100]; return 1; }
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (aw_tl[m].cp == cp) {
            while (aw_tl[m].s[n]) { out[n] = aw_tl[m].s[n]; n++; }
            return n ? n : -1;          /* -1: a letter that is left out (hard/soft sign) */
        }
        if (aw_tl[m].cp < cp) lo = m + 1; else hi = m - 1;
    }
    return 0;
}

#endif
