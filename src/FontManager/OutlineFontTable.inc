/* Font ID -> free font files. Keep in step with rom/fonts_blob.S. */
#include <stddef.h>
#include <stdint.h>
extern const uint8_t font_Caveat[];
extern const uint8_t font_Cinzel[];
extern const uint8_t font_CourierPrime_Bold[];
extern const uint8_t font_CourierPrime_BoldItalic[];
extern const uint8_t font_CourierPrime_Italic[];
extern const uint8_t font_CourierPrime_Regular[];
extern const uint8_t font_DancingScript[];
extern const uint8_t font_EBGaramond[];
extern const uint8_t font_EBGaramond_Italic[];
extern const uint8_t font_FiraSans_Bold[];
extern const uint8_t font_FiraSans_Book[];
extern const uint8_t font_FiraSans_BookItalic[];
extern const uint8_t font_FiraSansCompressed_Book[];
extern const uint8_t font_Inconsolata_Bold[];
extern const uint8_t font_Inconsolata_Regular[];
extern const uint8_t font_LiberationMono_Bold[];
extern const uint8_t font_LiberationMono_BoldItalic[];
extern const uint8_t font_LiberationMono_Italic[];
extern const uint8_t font_LiberationMono_Regular[];
extern const uint8_t font_LiberationSans_Bold[];
extern const uint8_t font_LiberationSans_BoldItalic[];
extern const uint8_t font_LiberationSans_Italic[];
extern const uint8_t font_LiberationSans_Regular[];
extern const uint8_t font_LiberationSerif_Bold[];
extern const uint8_t font_LiberationSerif_BoldItalic[];
extern const uint8_t font_LiberationSerif_Italic[];
extern const uint8_t font_LiberationSerif_Regular[];
extern const uint8_t font_NotoSansSymbols_Regular[];
extern const uint8_t font_NotoSansSymbols2_Regular[];
extern const uint8_t font_NotoSerif_Regular[];
extern const uint8_t font_UnifrakturCook_Bold[];
typedef struct { short id; const char* name; const uint8_t* style[4]; } OFEntry;   /* regular, bold, italic, bold italic */
static const OFEntry kOFTable[] = {
    { 2, "EB Garamond", { font_EBGaramond, NULL, font_EBGaramond_Italic, NULL } },
    { 3, "Liberation Mono", { font_LiberationMono_Regular, font_LiberationMono_Bold, font_LiberationMono_Italic, font_LiberationMono_BoldItalic } },
    { 4, "Inconsolata", { font_Inconsolata_Regular, font_Inconsolata_Bold, NULL, NULL } },
    { 5, "Dancing Script", { font_DancingScript, NULL, NULL, NULL } },
    { 6, "UnifrakturCook", { font_UnifrakturCook_Bold, NULL, NULL, NULL } },
    { 7, "Cinzel", { font_Cinzel, NULL, NULL, NULL } },
    { 8, "Fira Sans Compressed", { font_FiraSansCompressed_Book, NULL, NULL, NULL } },
    { 9, "Fira Sans", { font_FiraSans_Book, font_FiraSans_Bold, font_FiraSans_BookItalic, NULL } },
    { 11, "Noto Sans Symbols", { font_NotoSansSymbols_Regular, NULL, NULL, NULL } },
    { 12, "Caveat", { font_Caveat, NULL, NULL, NULL } },
    { 20, "Liberation Serif", { font_LiberationSerif_Regular, font_LiberationSerif_Bold, font_LiberationSerif_Italic, font_LiberationSerif_BoldItalic } },
    { 21, "Liberation Sans", { font_LiberationSans_Regular, font_LiberationSans_Bold, font_LiberationSans_Italic, font_LiberationSans_BoldItalic } },
    { 22, "Courier Prime", { font_CourierPrime_Regular, font_CourierPrime_Bold, font_CourierPrime_Italic, font_CourierPrime_BoldItalic } },
    { 23, "Noto Sans Symbols 2", { font_NotoSansSymbols2_Regular, NULL, NULL, NULL } },
    { 24, "Noto Serif", { font_NotoSerif_Regular, NULL, NULL, NULL } },
};
