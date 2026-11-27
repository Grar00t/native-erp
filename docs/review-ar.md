# مراجعة متطلبات Native ERP

## الصور والمحادثة السابقة

| الدليل | الوظيفة التي تظهر أو يشرحها المصدر | القرار في التطبيق |
|---|---|---|
| 164434 و164558 | بحث Windows يعرض WinUI 2 Gallery مع نتائج مجمّعة حسب النوع | حقل بحث واحد ونطاق للسجلات داخل الشركة |
| 164455 | نتيجة WINAPP معنونة «تشغيل الأمر». تحقق الجهاز من وجود winapp.exe | مسار البناء MSVC وCMake. يفيد WinApp CLI لاحقًا في الحزم وهوية التطبيق |
| 164510 | WPF Gallery وWPF UI وiNKORE تظهر كخيارات منفصلة | اختيار سجل وإظهار الحقول والأوامر في النافذة نفسها |
| 164526 | Avalonia Control Gallery ضمن نتائج البحث | تبديل اتجاه الواجهة وتجميع عناصر الإدخال. التطبيق الحالي مخصص لويندوز |
| 164632 | WinUI 2، WPF، Avalonia، MVVM Toolkit، iNKORE، AI Dev Gallery، Syncfusion، React Native Legacy | أخذ نمط الجدول وتحديد الصف والفلاتر. معارض الأدوات تبقى مراجع، وخيارات البحث الثانوية مثل الألعاب والمتجر خارج إجراءات ERP |
| تصور لوحة ERP السابقة | اختيار المؤسسة والبحث وملخصات الأعمال | اسم الشركة الحالية وعداد السجلات مشتقان من القاعدة |
| تصور Access Manager السابق | مصفوفة مستخدمين وأدوار وصلاحيات | يحتاج مخدم هوية وإنفاذًا لكل طلب. المتاح حاليًا فصل سجلات الشركات محليًا |

WPF وWinUI يعرضان عناصر الواجهة وأمثلة استخدامها. يعرض Syncfusion سلوك جداول البيانات. يعرض MVVM Toolkit فصل الأوامر عن حالة الواجهة في تطبيقات .NET. استُخدم في C فصل واجهة Win32 عن معاملات القاعدة. AI Dev Gallery يعرض أمثلة استدلال محلي، ووجوده في نتائج بحث ويندوز لا يضيف مطلب استدلال إلى برنامج العقود. React Native Gallery وiNKORE مرجعان لمقارنة التفاعل والسمات. لم تُنسخ أيقونات هذه المعارض أو شيفرتها.

المراجع: [WinApp CLI](https://learn.microsoft.com/windows/apps/dev-tools/winapp-cli/) · [WPF Gallery](https://github.com/microsoft/WPF-Samples/tree/main/Sample%20Applications/WPFGallery) · [Windows samples](https://learn.microsoft.com/windows/uwp/get-started/get-uwp-app-samples) · [Syncfusion grid](https://www.syncfusion.com/winui-controls/datagrid) · [AI Dev Gallery](https://learn.microsoft.com/windows/ai/ai-dev-gallery/)

## النصان

النص المنتهي بـ 163945 يضم ذاكرة تخص تفضيلات العمل ومشاريع أخرى وبيانات شخصية. تعليمات الواجهة في الأسطر 1–10 و152–181 أسست اختيار العربية والإنجليزية المنفصلتين والتخزين المحلي. السطر 149 يربط المشروع بالشركات والفروع وPostgreSQL وتصميم widget.h. استُخدمت تجربة MyApp في التفريق بين تطبيق الممتلكات القديم والمنتج الجديد. لم تُنقل بيانات الجامعة أو نص الذاكرة إلى المستودع.

في النص المنتهي بـ 164057 تشرح الأسطر 11–220 القارئ والفاحص والمحرر وبدائل OCR. تتكرر من السطر 804 تقريبًا. وتغطي الأسطر 245–788 نطاق ERP والعقود والمشتريات والميزانية والتوطين. عبارات الدفع و«عيّن زميلك» تخص واجهة الخدمة المنقول عنها النص. لم تدخل في التطبيق. الأرقام 248 و84.6 مليون تخص تصورًا توضيحيًا، لذلك تستمد الواجهة أعدادها من المعاملات المحفوظة.

## استعادة السجلات في الإصدار 0.2.0

من قائمة **مساحة العمل** اختر **نسخ مساحة العمل احتياطيًا**، وحدد اسم ملف جديد ثم اضغط **حفظ نسخة احتياطية**. تستطيع متابعة التسجيل بعد انتهاء النسخ. إذا سجل مستخدم آخر معاملة أثناء النسخ، تشمل النسخة المعاملات المحفوظة عند بدء اللقطة فقط.

من **استعادة مساحة العمل** اختر ملف النسخة واضغط **فحص المصدر** لعرض عدد الشركات والعقود وأوامر الشراء والاستلام والفواتير وقيود اليومية والحركات. اختر اسمًا جديدًا واضغط **استعادة إلى ملف جديد** ثم **فتح المساحة المستعادة**. يعرض شريط العنوان مسار الملف الذي ستُسجّل فيه. لإعادة فتحه في اليوم التالي اختر **فتح مساحة عمل موجودة**. إذا تعذر فتح القاعدة الأصلية، تظهر نافذة الاستعادة تلقائيًا. ويمكن تشغيلها مباشرة بالأمر `NativeERP.exe --recover`.

تحتوي النسخة على سجلات قاعدة البيانات. احفظ ملفات PDF والصور وإعدادات اللغة بصورة مستقلة. يمكن لمن يملك صلاحية قراءة ملف النسخة الاطلاع على محتواه.

## قواعد المعاملات

| المرجع | ما اعتُمد | حدود النسخة |
|---|---|---|
| Oracle Enterprise Contracts | رقم عقد فريد لكل شركة، حالة انتقال، قيمة، أثر للحركة | التفاوض والتوقيع والبنود والضمانات والتجديد والدفعات تحتاج نماذج أعمال مستقلة |
| Odoo multi-company | هوية الشركة جزء من مفاتيح المستندات والربط. يقبل النظام الرقم نفسه في شركتين | لا يوجد خادم مستخدمين أو تقييد وصول داخل نفس ملف البيانات |
| Dynamics 365 Finance | مطابقة أمر الشراء والاستلام والفاتورة. السماحية السعرية صفر. تراكم الاستلام والفوترة الجزئيين | سطر واحد للأمر. الضرائب ومصاريف الشحن والمرتجعات غير منفذة |
| ERPNext immutable ledger | حفظ حركة الترحيل ومنع تعديلها أو حذفها عبر SQL المعتاد | التصحيح اليدوي بقيد جديد معاكس. ربط العكس بالأصل وتعدد سطور القيد وحساب الأرصدة الختامية لم تنفذ |
| SAP والتكامل بين المالية وسلسلة الإمداد | المرجع بين المستندات يُحفظ داخل معاملة واحدة مع سجل الحركة | لا توجد وحدات إنتاج أو رواتب أو تخطيط موارد |
| Nextcloud | واجهة WebDAV تصلح لحفظ نسخ المستندات في تكامل اختياري | لم يُنفذ موصل WebDAV أو مزامنة تلقائية |
| ZATCA | تخصيص الفوترة السعودية يستلزم متطلبات الفوترة الإلكترونية والتكامل للفئات المعنية | المستند المسجل فاتورة مورد داخلية. لا يصدر النظام فاتورة ضريبية معتمدة |

المراجع: [Oracle Contracts](https://docs.oracle.com/en/cloud/saas/sales/oacts/overview-of-contracts-offering.html) · [Odoo](https://www.odoo.com/documentation/19.0/applications/general/companies/multi_company.html) · [Microsoft Finance](https://learn.microsoft.com/dynamics365/finance/accounts-payable/three-way-matching-policies) · [ERPNext](https://docs.frappe.io/erpnext/immutable-ledger-in-erpnext) · [Nextcloud](https://docs.nextcloud.com/server/stable/developer_manual/client_apis/WebDAV/basic.html) · [ZATCA](https://www.zatca.gov.sa/en/E-Invoicing/Introduction/FAQ/Pages/default.aspx)

## أدوات إيرفان والمستندات

تعرض شارة قسم الصور وPDF العدد 47. العد المباشر لقوائم الصفحة والنص المرفق يعطي 48 مدخلًا: 10 للضغط والتحجيم، و23 للتحويل والتحرير، و15 لـPDF. صفحات الحدود الثابتة اختصارات لقاعدة قياس واحدة. للجرد المحلي 315 ملفًا مباشرًا في tools و206 في ar/tools بتاريخ الفحص، وتشمل الأعداد صفحات الفهارس. ملف tools.tsv يربط كل مدخل من القسم بوظيفة التطبيق أو بقيد واضح. لا حاجة لقائمة أدوات تطوير وألعاب داخل دفتر المشتريات. أقسام المال والسلامة والشبكات والخدمات وروابط الحسابات جزء من الموقع المرجعي. لم تدخل ملفات HTML أو أسماء العملاء أو العلامة التجارية ضمن الحزمة.

اعتمدت قراءة PDF على الواجهات العامة في PDFium، ومنها FPDFTextObj_GetText وFPDFText_SetText وFPDFPage_GenerateContent وFPDF_SaveAsCopy. إعادة فتح الملف وفحص النص شرط نجاح التحرير. ضبط حدود النص ومجموعة الخطوط مقصود لأن بعض ملفات PDF تضم جزءًا من الخط فقط، وإضافة حروف عربية إليه تحتاج تشكيلًا وربط glyphs وخرائط Unicode واختبارًا بصريًا. يستخدم ترتيب الصفحات ودمجها PDFium أيضًا. قد يفيد QPDF في التحويلات البنيوية وحفظ بعض خصائص المستند. MuPDF وSumatraPDF وPoDoFo مراجع وظيفية. لم يُضمَّن أي منها. يتضمن توزيع PDFium إشعارات مكوناته وتُنقل معه.

اقتُرحت GOCR وOcrad وWindows.Media.Ocr وPaddleOCR وONNX Runtime في المحادثة السابقة. تظل المقارنة هنا معمارية. لا توجد نتيجة اختبار لدقة أي محرك على العربية أو على نماذج الجرد. قارئ الصفحة المصورة يعمل بمعزل عن استعادة النص من صورة. لم يُثبت وصول شيفرة PDF إلى جميع تنسيقات مستندات المستخدم.

المراجع: [فهرس الأدوات](https://irfanaslam.io/tools/image-pdf) · [PDFium C API](https://pdfium.googlesource.com/pdfium/+/refs/heads/main/public/fpdf_edit.h) · [PDFium binaries](https://github.com/bblanchon/pdfium-binaries/releases/tag/chromium%2F8179) · [QPDF](https://github.com/qpdf/qpdf) · [Windows Imaging Component](https://learn.microsoft.com/windows/win32/wic/-wic-about-windows-imaging-codec)

## اتصال سطح المكتب

في جلسة الدعم يحافظ الموظف على البحث عن العقد أو الفاتورة بينما تفتح نافذة Windows منفصلة. Quick Assist يتطلب الإنترنت، ويطلب موافقة الشخص الذي يشارك الشاشة، ثم موافقة طلب التحكم. Windows Remote Assistance يتيح الدعوات وفق إعدادات الجهاز والشبكة. يوجد كذلك نموذج RDP لاسم الجهاز أو IPv4 والمنفذ. يستخدم mstsc مع مطالبة بيانات الدخول، ويصلح لجهاز جُهز لاستقبال RDP عبر الشبكة الداخلية. لا يستضيف Native ERP خادم جلسات، ولا يفتح منفذًا عند بدء التشغيل. إصدار بروتوكول مستقل ووسيط عبور NAT يحتاجان تنفيذًا واختبارات اتصال بين جهازين.

المراجع: [Quick Assist](https://learn.microsoft.com/windows/client-management/client-tools/quick-assist) · [Windows Remote Assistance](https://support.microsoft.com/en-us/windows/apps/solve-pc-problems-remotely-with-remote-assistance) · [TeamViewer attended support](https://www.teamviewer.com/en-us/global/support/knowledge-base/teamviewer-remote/remote-control/provide-attended-remote-support/)

[Microsoft mstsc](https://learn.microsoft.com/windows-server/administration/windows-commands/mstsc)
