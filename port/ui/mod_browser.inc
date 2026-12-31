/* Main menu extension. Shares the replay overlay's window-thread input,
 * font, logical coordinates and pause lifecycle. */
static struct {
    char names[128][64], next[64], notice[128];
    ModInfo info;
    int n, row, manifest, suit, hidden, resources, visuals, shared, arms;
} browser;

static void browse_row(int row)
{
    browser.row=SDL_clamp(row,0,SDL_max(0,browser.n-1));
    browser.notice[0]=0;
    if (!browser.n) return;
    const char *name=browser.names[browser.row];
    browser.manifest=mod_manifest(name,&browser.info);
    if (browser.manifest<=0) {
        if (!browser.manifest) port_mod_set_info(name,browser.info.name,sizeof browser.info.name);
        if (!browser.info.name[0]) SDL_strlcpy(browser.info.name,name,sizeof browser.info.name);
    }
    char path[1300];
    PbaSpec suit;
    browser.suit=pba_name_valid(name) && port_pba_read(name,&suit);
    browser.hidden=browser.suit && mod_suit_hidden(name);
    browser.resources=mod_has_resources(name);
    browser.shared=browser.resources && mod_has_shared_resources(name);
    browser.visuals=browser.arms=0;
    for (int i=1;i<5;i++)
        if (port_mod_type(port_pack_dir(replay_pack_kind[i],name,path,sizeof path))==2) {
            browser.visuals=1;
            if (i==2) browser.arms=1;
        }
}

static void browse_refresh(void)
{
    char path[1200];
    snprintf(path,sizeof path,"%s/active.txt",port_mods_dir);
    char *next=SDL_LoadFile(path,NULL);
    if (next) next[strcspn(next,"\r\n")]=0;
    SDL_strlcpy(browser.next,next && pba_name_valid(next) ? next : "off",sizeof browser.next);
    SDL_free(next);
    browser.n=mod_catalog(browser.names,128);
    browse_row(browser.row);
}

static void open_mods(void)
{
    old_mute=port_audio_mute;
    port_audio_mute=1;
    port_music_pause(1);
    playing=drag=hidden=warning=0;
    browsing_mods=1;
    SDL_SetAtomicInt(&opened,1);
    browse_refresh();
}

static void change_mod(int action)
{
    if (!browser.n) return;
    const char *name=browser.names[browser.row];
    int ok=1;
    if (action==0 && browser.suit) {
        ok=mod_show_suit(name,browser.hidden);
        if (ok) browser.hidden=!browser.hidden;
    } else if (action==1 && browser.visuals) {
        mod_visual_set(mod_visual_active(name) ? "" : name);
    } else if (action==2 && browser.resources) {
        char path[1200], tmp[1210];
        const char *next=SDL_strcasecmp(browser.next,name) ? name : "off";
        snprintf(path,sizeof path,"%s/active.txt",port_mods_dir);
        snprintf(tmp,sizeof tmp,"%s.tmp",path);
        ok=SDL_SaveFile(tmp,next,strlen(next)) && SDL_RenamePath(tmp,path);
        if (ok) SDL_strlcpy(browser.next,next,sizeof browser.next);
    } else return;
    SDL_strlcpy(browser.notice,ok ? (action==2 ? "Saved for the next launch." : "Saved.") :
                "Could not save. Check folder permissions.",sizeof browser.notice);
}

static int mod_event(const SDL_Event *e)
{
    int key=e->type==SDL_EVENT_KEY_DOWN ? e->key.scancode : 0;
    int click=e->type==SDL_EVENT_MOUSE_BUTTON_DOWN && e->button.button==SDL_BUTTON_LEFT;
    if (click) mouse_at(e->button.x,e->button.y);
    if (key && e->key.repeat && key!=SDL_SCANCODE_UP && key!=SDL_SCANCODE_DOWN) return 1;
    if (warning) {
        if (key==SDL_SCANCODE_ESCAPE || (click && hit(136,515,230,38))) warning=0;
        else if (key==SDL_SCANCODE_RETURN || key==SDL_SCANCODE_KP_ENTER ||
                 (click && hit(564,515,260,38))) start();
    } else if (key==SDL_SCANCODE_ESCAPE || (click && hit(778,552,138,38))) back();
    else if (key==SDL_SCANCODE_F5 || (click && hit(741,50,175,38))) browse_refresh();
    else if (e->type==SDL_EVENT_MOUSE_WHEEL) {
        float dy=e->wheel.y * (e->wheel.direction==SDL_MOUSEWHEEL_FLIPPED ? -1 : 1);
        if (dy) browse_row(browser.row+(dy>0 ? -1 : 1));
    } else if (key==SDL_SCANCODE_DOWN || key==SDL_SCANCODE_UP)
        browse_row(browser.row+(key==SDL_SCANCODE_UP ? -1 : 1));
    else if (key==SDL_SCANCODE_PAGEUP || (click && hit(44,552,85,38))) browse_row(browser.row-8);
    else if (key==SDL_SCANCODE_PAGEDOWN || (click && hit(137,552,85,38))) browse_row(browser.row+8);
    else if (click && hit(44,150,343,8*46)) {
        int row=browser.row/8*8+(int)(my-150)/46;
        if (row<browser.n) browse_row(row);
    } else for (int i=0;i<3;i++)
        if (key==SDL_SCANCODE_1+i || (click && hit(438,329+i*50,450,38))) change_mod(i);
    return key || e->type==SDL_EVENT_MOUSE_BUTTON_DOWN || e->type==SDL_EVENT_KEY_UP || e->type==SDL_EVENT_MOUSE_BUTTON_UP ||
           e->type==SDL_EVENT_MOUSE_MOTION || e->type==SDL_EVENT_TEXT_INPUT;
}

/* Keep user-supplied captions inside their panels. */
static void mod_text(int x,int y,int width,int size,unsigned colour,const char *s)
{
    char text[384];
    SDL_strlcpy(text,s,sizeof text);
    float w=0;
    for (int i=0;text[i];i++) {
        unsigned c=(unsigned char)text[i];
        w+=glyph[(c<32 || c>=128 ? '?' : c)-32].xadvance*size/48.f;
        if (w>width) {
            strcpy(text+SDL_max(0,i-3),"...");
            break;
        }
    }
    label(x,y,size,colour,text);
}

static void draw_mods(void)
{
    if (warning) {
        box(106,66,748,516,PANEL);
        box(106,66,748,3,ACCENT);
        label(136,122,32,GOLD,"Missing or inactive mods");
        label(136,159,19,WHITE,"This recording uses the following content.");
        for (int i=0;i<missing_count;i++)
            mod_text(136,201+i*28,685,19,ACCENT,missing[i]);
        label(136,480,18,MUTED,"Playback may look different or fall out of sync. No mods will be installed.");
        button(136,515,230,"Esc    Back",0);
        button(564,515,260,"Enter    Play anyway",1);
        return;
    }
    char line[512];
    label(44,82,36,ACCENT,"MODS");
    button(741,50,175,"F5    Refresh",0);
    snprintf(line,sizeof line,"Resources now    %s      /      Next launch    %s",
             *port_resource_name ? port_resource_name : "off",browser.next);
    mod_text(44,119,872,19,WHITE,line);
    box(44,134,872,1,0x474737);
    button(778,552,138,"Esc    Back",0);
    if (!browser.n) {
        label(44,210,26,WHITE,"No mods found");
        label(44,251,19,MUTED,"Add a mod folder or ZIP to Mods, then press F5.");
        return;
    }
    int first=browser.row/8*8;
    for (int i=0;i<8 && i+first<browser.n;i++) {
        int y=150+i*46, on=i+first==browser.row;
        box(44,y,343,42,on ? 0x383324 : hit(44,y,343,42) ? 0x232421 : PANEL);
        if (on) box(44,y,4,42,ACCENT);
        mod_text(61,y+27,312,20,on ? WHITE : MUTED,browser.names[first+i]);
    }
    button(44,552,85,"Prev",0);
    button(137,552,85,"Next",0);
    snprintf(line,sizeof line,"%d / %d",browser.row+1,browser.n);
    label(242,577,19,MUTED,line);
    box(410,150,506,364,PANEL);
    ModInfo *m=&browser.info;
    const char *name=browser.names[browser.row];
    mod_text(438,194,450,26,WHITE,m->name);
    snprintf(line,sizeof line,"%s%s%s%s",*m->version ? "v" : "",m->version,
             *m->author ? "    by " : "",m->author);
    mod_text(438,224,450,18,ACCENT,browser.manifest<0 ? "Invalid mod.json. Using folder defaults." :
             !browser.manifest ? "Legacy mod" : line);
    const char *desc=m->description;
    for (int i=0;i<3 && *desc;i++) {
        int n=SDL_min(45,(int)strlen(desc));
        if (desc[n]) {
            int j=n;
            while (j && desc[j]!=' ') --j;
            if (j) n=j;
        }
        snprintf(line,sizeof line,"%.*s",n,desc);
        mod_text(438,255+i*21,450,17,MUTED,line);
        desc+=n;
        while (*desc==' ') desc++;
    }
    if (browser.suit) button(438,329,450,browser.hidden ? "1    Show suit in Outfitting" : "1    Hide suit from Outfitting",0);
    if (browser.visuals) button(438,379,450,mod_visual_active(name) ? "2    Disable visual set" :
        browser.arms ? "2    Apply visuals and arms" : "2    Apply local visuals",0);
    if (browser.resources) button(438,429,450,SDL_strcasecmp(browser.next,name) ?
        "3    Use resources next launch" : "3    Disable resources next launch",0);
    if (!browser.resources && !browser.suit && !browser.visuals)
        label(438,355,18,GOLD,"No supported content found.");
    char skin[64];
    const char *status=browser.notice;
    if (!*status && browser.arms) status="Arm packs can change where shots start.";
    else if (!*status && browser.suit && mod_client_skin(name,skin)) {
        snprintf(line,sizeof line,"Local skin    %s",skin);
        status=line;
    } else if (!*status && browser.shared) status="Shared resources. Visual packs stay local.";
    else if (!*status && browser.suit) status="Suit stats and loadout affect gameplay.";
    else if (!*status && (browser.resources || browser.visuals)) status="Client-only content";
    mod_text(438,495,450,17,GOLD,status);
    label(410,577,17,MUTED,"Up / Down    Select mod");
}
