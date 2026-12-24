#include "config/config.h"
#if USE_GUI_INTERFACE > 0

#include <stdio.h>
#include "system/util.h"
#include "../GUI/gui_ops.h"
#include "../GUI/gui_edit.h"
#include "../GUI/gui_lists.h"
#include "../GUI/dp_lists.h"
#include "../GUI/flash_images.h"

#include "debug/debug_helper.h"

#if defined(RP2040_M0_1) || defined(CORE1_SIM)
  /* Assemble Version String from Version numbers */
  const char LVGL_VersinfoStr1[] = STR(LVGL_VERSION_MAJOR) "." STR(LVGL_VERSION_MINOR) "." STR(LVGL_VERSION_PATCH);

  static const GUI_Font_T DefinedFonts[] =
  {
    {"Montserrat",   14, &lv_font_montserrat_14 },

    // {"Adlam",      24, &rb_font_adlam_24 },
    // {"Adlam",      40, &rb_font_adlam_40 },
  /*
    {"Adlam",        60, &rb_font_adlam_60 },
    {"Adlam",        80, &rb_font_adlam_80 },
    {"Adlam",      100, &rb_font_adlam_100 },
    {"Adlam",      120, &rb_font_adlam_120 },
  */
    // {"Stencil",     24, &w_font_stencil_24 },
    // {"Stencil",     40, &w_font_stencil_40 },
   /*  {"Stencil",     60, &w_font_stencil_60 },
    {"Stencil",     80, &w_font_stencil_80 },
    {"Stencil",    100, &w_font_stencil_100 },
    {"Stencil",    120, &w_font_stencil_120 },
  */
    {"BahnSbC",      24, &w_font_bahn_sbc_24 },
    {"BahnSbC",      40, &w_font_bahn_sbc_40},
    {"BahnSbC",      60, &w_font_bahn_sbc_60 },
    {"BahnSbC",      80, &w_font_bahn_sbc_80 },
    {"BahnSbC",     100, &w_font_bahn_sbc_100 },
    {"BahnSbC",     120, &w_font_bahn_sbc_120},

  };

  LV_IMAGE_DECLARE(Idiot_Rund_240px);
  LV_IMAGE_DECLARE(img_needle00);
  LV_IMAGE_DECLARE(Achtung);
  static const GUI_RawImage_T DefinedImages[] =
  {
    {"Achtung",     &Achtung },
    {"DerIdiot",    &Idiot_Rund_240px },
    {"ScNeedle0",   &img_needle00 },
  };

  GUI_RawImage_T          *AllImages1;
  uint8_t                 AllImagesNum1;         /* number of defined images */
  GUI_Font_T              *AllFonts1;
  uint8_t                 AllFontNum1;           /* number of defined fonts */
#endif /* defined(RP2040_M0_1) || defined(CORE1_SIM) */

#if defined(RP2040_M0_0)
  const char              *LVGL_VersinfoStr0;    /* Ptr to LVGL Version string    */
  #if 0
  GUI_RawImage_T          *AllImages0;           /* Array of all Fonts Core0      */ 
  uint8_t                 AllImagesNum0;         /* number of defined fonts Core0 */
  GUI_Font_T              *AllFonts0;            /* Array of all Fonts Core0      */ 
  uint8_t                 AllFontNum0;           /* number of defined fonts Core0 */
  #define ALL_IMAGES      AllImages0
  #define ALL_IMAGESNUM   AllImagesNum0 
  #define ALL_FONTS       AllFonts0
  #define ALL_FONTNUM     AllFontNum0 
  #endif
#else
  #define ALL_IMAGES      AllImages1
  #define ALL_IMAGESNUM   AllImagesNum1 
  #define ALL_FONTS       AllFonts1
  #define ALL_FONTNUM     AllFontNum1 
#endif

/* Font idx to use in default style */
#define DEFAULT_FONTNUM     5        /* Bahn Semibold Condensed 100 */
/* Font to use, if above font does not exist */
#define FALLBACK_FONTNUM    0        /* Montserrat 14 */
/* Image idx to use in default image */
#define DEFAULT_IMAGENUM     0        /* random krempel */

/******************************************************************************
 * @brief  Initialize cur_style, cur_label, cur_act, ...  from def_style, 
 *         def_label, def_arc, ...
 *         Only sense is to have a handy preset for manual editing
 ******************************************************************************/
void GUI_Init_Curr_Elems(bool b)
{
    UNUSED(b);
    List_Elem_T *ll;
    /* initialize all current elements with their static default setting */
    cur_screen  = def_screen;
    cur_style   = def_style;
    cur_label   = def_label;
    cur_arc     = def_arc;
    cur_scale   = def_scale; 
    cur_image   = def_image;
    cur_dp      = def_dp;

    /* Now the default setting may be enhanced */

    /* Set the textfont of the default style */
    /* First try to use DEFAULT_FONTNUM, if not exit FALLBACK_FONTNUM */
    /* LL_find_nth: First element has search index 1 ! */
    ll = LL_find_nth ( GUI_ITEM_LIST, GUI_ELEM_FONT, DEFAULT_FONTNUM+1 );
    if ( !ll ) ll = LL_find_nth ( GUI_ITEM_LIST, GUI_ELEM_FONT, FALLBACK_FONTNUM+1 );

    if ( ll ) {
        cur_style.textfont = ll->ll_lvgl_obj;
        STYLE_SET_PROP(&cur_style, STYLE_TEXTFONT);
    }
    /* Set the image of the default image */
    ll = LL_find_nth ( GUI_ITEM_LIST, GUI_ELEM_RAWIMG, DEFAULT_IMAGENUM+1 );
    if ( ll ) {
        cur_image.image = ll->ll_lvgl_obj;
        STYLE_SET_PROP(&cur_image, IMAGE_IMAGE);
    }
}


#if defined(RP2040_M0_1) || defined(CORE1_SIM)

/******************************************************************************
 * @brief Initialize GUI, to be called after all other initialization steps 
 *        Steps to be done
 *        1) Init list of available Fonts, directly on Core1, by IPC on Core 0
 * @note  Core1 implementation
 *****************************************************************************/     
void GUI_Init_Ops_Core1(void)
{
  AllImages1    = (GUI_RawImage_T *)DefinedImages;
  AllImagesNum1 = sizeof(DefinedImages) / sizeof(GUI_RawImage_T);
  AllFonts1     = (GUI_Font_T *)DefinedFonts;
  AllFontNum1   = sizeof(DefinedFonts) / sizeof(GUI_Font_T);
  GUI_Init_Images_Core1();
  GUI_Init_Fonts_Core1();
  //COP***** 035 *****
  GUI_Init_FlashImages_Core1();


  /* Update curent elements with font settings */  
  GUI_Init_Curr_Elems(true);
}
#endif
#if defined(RP2040_M0_0)
  #include "system/ipc_msg.h"

    /******************************************************************************
     * @brief Get the image list from core1 and store in global item list of core0
     *        Core0 implementation
     * @note  The Callback function "GUI_Init_Images_Core0" has to call 
     *        "GUI_InitOps_Fonts_Core0" as last step!
     *****************************************************************************/     
    void GUI_InitOps_GUIinfo_Core0(bool b)
    {
      UNUSED(b);
      Core0_Qry_GUIinfo(NULL, GUI_Init_Curr_Elems);
    }

    /******************************************************************************
     * @brief Initialize GUI, to be called after all other initialization steps 
     *        Steps to be done
     *        1) Init list of available Fonts, directly on Core1, by IPC on Core 0
     *        2) store font info in global GUI element list of Core 0
     * @note  Core0 implementation
     *****************************************************************************/     
    void GUI_InitOps_VInfo_Core0(bool b)
    {
      UNUSED(b);
      Core0_Qry_Versioninfo(NULL, GUI_InitOps_GUIinfo_Core0);
      /* Do Image Info Initialisation when querying Version info is done    */
    }

  /******************************************************************************
   * @brief Initialize GUI, to be called after all other initialization steps 
   *        Steps to be done
   *        1) Get LVGL Version String Ptr from Core1 and store it in Core0
   *        2) Init list of available Images, directly on Core1, by IPC on Core 0
   *        3) store image info in global GUI element list of Core 0
   *        4) Init list of available Fonts, directly on Core1, by IPC on Core 0
   *        5) store font info in global GUI element list of Core 0
   *        This is done sequentially by calling the following step by callback
   *        on finalization of the step before
   * @note  Core0 implementation
   *****************************************************************************/     
  void GUI_Init_Ops_Core0(void)
  {
      GUI_InitOps_VInfo_Core0(true);
  }

  void GUI_Reset_GUI_Core0( void)
  {
      Core0_Send_GUIreset(NULL, NULL);
  }

#endif /* RP2040_M0_0 */

#if RP2040_M0_1 || defined(CORE1_SIM)
    /******************************************************************************
     * @brief Delete all GUI elements / LVGL elements
     *****************************************************************************/     
    void GUI_Reset_GUI_Core1( void)
    {
        List_Elem_T* next;
        List_Elem_T* ll;

        DEBUG_PRINTF("Core1: GUI-Reset start ...\n"); 
    
        /* first run: delete all widgets */
        ll = GUI_item_list;
        while ( ll ) {
            // ll will be deleted below, so save ptr to next elem 
            next = LL_next(ll);  
            if ( ll->ll_type != GUI_ELEM_FONT && ll->ll_type != GUI_ELEM_RAWIMG && ll->ll_type != GUI_ELEM_STYLE ) {
                GUI_delete_entry_Core1(ll->ll_entry, ll->ll_type );
            }
            ll = next;
        }

        /* second run: reset all styles */
        ll = GUI_item_list;
        while ( ll ) {
            // ll will be deleted below, so save ptr to next elem 
            next = LL_next(ll);  
            if ( ll->ll_type == GUI_ELEM_STYLE ) {
                GUI_delete_entry_Core1(ll->ll_entry, ll->ll_type ); 
            }         
            ll = next;
        }

        /* third: delete all datapoints */
        DP_Reset(&GUI_DP_LIST);

        /* finaylly clear screen */
        lv_obj_clean(lv_scr_act());

        DEBUG_PRINTF("Core1: GUI-Reset finished\n"); 
    }

    /******************************************************************************
     * functions to send error/diagnostics msgs to i2c master via Core0
     *****************************************************************************/     

    #include "system/ipc_msg.h"

    #define ERRBUFLEN 80
    /* make sure, the IPC transfer buf is capable to store the err msg buffer */
    #if  IPC_BUFSIZE < ERRBUFLEN 
        #error "Error Msg Buffer too large"
    #endif

    char errbuf[ERRBUFLEN];
    //COP***** 014 *****
    static uint8_t lost_errmsgs = 0;     /* number of msgs dropped while IPC was busy */

    /***************************************************************************
    * COP***** 014 *****
    * errbuf may only be written, if no IPC msg is in progress (it is copied in
    * the FSM's send state later). Otherwise count the msg as lost.
    * Returns the number of chars written as prefix "(+n lost) " into errbuf
    * or -1, if the msg cannot be sent now.
    ***************************************************************************/
    static int i2c_err_prepare ( void )
    {
      if ( IPC_Busy() ) {
        if ( lost_errmsgs < 255 ) lost_errmsgs++;
        return -1;
      }
      if ( lost_errmsgs == 0 ) return 0;
      int n = snprintf(errbuf, ERRBUFLEN, "(+%u lost) ", lost_errmsgs);
      return ( n < 0 || n >= ERRBUFLEN ) ? 0 : n;
    }

    /***************************************************************************
    * COP***** 014 *****
    * send errbuf, reset lost counter on success
    ***************************************************************************/
    static void i2c_err_send ( void )
    {
      if ( Core1_SendErrMsg(errbuf, NULL ) ) {
        lost_errmsgs = 0;
      } else if ( lost_errmsgs < 255 ) {
        lost_errmsgs++;
      }
    }
    /*** EOC ***/

    /***************************************************************************
    * @brief put a string with specified length to output buffer
    * @param str  - character vector
    * @param len  - length of this vector
    * @note  if not all characters will fit into output buffer, partial string
    *        only is copied.
    ***************************************************************************/
    void i2c_putsl( const char *in, uint8_t len )
    {
      //COP***** 014 *****
      int ofs = i2c_err_prepare();
      if ( ofs < 0 ) return;
      uint8_t maxlen = ( len >= ERRBUFLEN-ofs ? ERRBUFLEN-1-ofs : len );
      memcpy_fast(errbuf+ofs, in, maxlen);
      /* append terminating \0 */
      *(errbuf+ofs+maxlen) = '\0';

      /* Send buffer to core 0 */
      //COP***** 014 *****
      i2c_err_send();
    }

    /******************************************************************************
     * @brief put a NULL terminated stringto output buffer
     * @param str  - NULL terminated character vector
     * @note  if not all characters will fit into output buffer, partial string
     *        only is copied.
     *****************************************************************************/
    void i2c_puts(const char *in)
    {
      i2c_putsl(in, strlen(in) );
    }

    /***************************************************************************
    * @brief pprintf function to write to output buffer
    * @param standard printf arguments
    * @note  if not all characters will fit into output buffer, partial printf
    *        result only is copied.
    ***************************************************************************/
    void i2c_printf(const char *format, ...)
    {
      //COP***** 014 *****
      int ofs = i2c_err_prepare();
      if ( ofs < 0 ) return;
      /* write to output buffer */
      va_list args;
      va_start (args, format);
      //COP***** 014 *****
      int16_t written = vsnprintf(errbuf+ofs,ERRBUFLEN-ofs, format,args );
      va_end (args);

      /* Send buffer to core 0 */
      //COP***** 014 *****
      i2c_err_send();
    }


#endif /* RP2040_M0_1 || defined(CORE1_SIM) */



#endif /*  USE_GUI_INTERFACE > 0 */ 

