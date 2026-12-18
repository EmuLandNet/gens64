# C/C++ string literal groups (adjacent literals concatenated) with positions and call context
import re
def unescape(s):
    out=[];i=0
    while i<len(s):
        c=s[i]
        if c=='\\' and i+1<len(s):
            n=s[i+1]
            if n=='n': out.append('\n'); i+=2; continue
            if n=='t': out.append('\t'); i+=2; continue
            if n=='r': out.append('\r'); i+=2; continue
            if n=='"': out.append('"'); i+=2; continue
            if n=='\\': out.append('\\'); i+=2; continue
            if n=="'": out.append("'"); i+=2; continue
            if n=='x':
                m=re.match(r'[0-9a-fA-F]{1,2}',s[i+2:])
                out.append(chr(int(m.group(0),16))); i+=2+len(m.group(0)); continue
            if n.isdigit():
                m=re.match(r'[0-7]{1,3}',s[i+1:]); out.append(chr(int(m.group(0),8))); i+=1+len(m.group(0)); continue
            out.append(n); i+=2; continue
        out.append(c); i+=1
    raw=''.join(out)
    # \xE2\x80\xBA style utf-8 byte escapes -> decode
    try: return raw.encode('latin-1').decode('utf-8')
    except Exception: return raw
def groups(src):
    i=0;n=len(src);res=[]
    cur=None
    while i<n:
        if src.startswith('//',i):
            j=src.find('\n',i); i=n if j<0 else j; continue
        if src.startswith('/*',i):
            j=src.find('*/',i+2); i=n if j<0 else j+2; continue
        c=src[i]
        if c=="'":
            j=i+1
            while j<n and src[j]!="'": j+=2 if src[j]=='\\' else 1
            i=j+1; cur=None; continue
        if c=='"':
            # raw string R"( not handled
            j=i+1
            while j<n and src[j]!='"': j+=2 if src[j]=='\\' else 1
            body=src[i+1:j]
            if cur is not None and src[cur['end']:i].strip()=='' :
                cur['end']=j+1; cur['raw']+=body
            else:
                # check between: only whitespace/comments? handled by strip on plain
                cur={'start':i,'end':j+1,'raw':body}; res.append(cur)
            i=j+1; continue
        if not c.isspace(): 
            if cur is not None and src[cur['end']:i+1].strip()!='': cur=None
        i+=1
    for g in res:
        g['value']=unescape(g['raw'])
        # call context: nearest unmatched '(' before start
        depth=0;k=g['start']-1;fn=None;argi=0
        while k>=0:
            ch=src[k]
            if ch in ')]}': depth+=1
            elif ch in '([{':
                if depth==0:
                    if ch=='(':
                        m=re.search(r'([A-Za-z_][A-Za-z0-9_:>.\-]*)\s*$',src[max(0,k-80):k])
                        fn=m.group(1) if m else ''
                    else: fn='{'
                    break
                depth-=1
            elif ch==',' and depth==0: argi+=1
            elif ch==';' and depth==0: break
            k-=1
        g['fn']=fn; g['argi']=argi
    return res
